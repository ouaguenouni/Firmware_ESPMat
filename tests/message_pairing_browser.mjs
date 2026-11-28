// Exercise the actual scripts on both origins. The recipient is the native firmware crypto fixture.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { spawn } from 'node:child_process';
import { once } from 'node:events';
import { createInterface } from 'node:readline';
import vm from 'node:vm';
import * as cryptoHelpers from '../docs/message-crypto.mjs';

const web=path=>readFileSync(new URL(path,import.meta.url),'utf8');
const home=web('../docs/index.html'), device=web('../web/box.html');
const scripts=names=>names.map(n=>web('../docs/'+n).replace(/^import [^\n]+\n/gm,'').replace(/^export /gm,'')).join('\n');
const phoneScript=scripts(['courrier.mjs','phone-inbox.mjs','phone.mjs']);
const radioScript=device.match(/<script>([\s\S]*?)<\/script>/)[1];
const local='http://192.168.1.85', site='https://ouaguenouni.com/Firmware_ESPMat/';
const token='0123456789abcdef0123456789abcdef', pin='057921';
const native=spawn(process.argv[2],[String(Math.floor(Date.now()/1000))],{stdio:['pipe','pipe','inherit']});
const ended=once(native,'exit'), lines=createInterface({input:native.stdout})[Symbol.asyncIterator]();
async function deviceLine(text){native.stdin.write(text+'\n');return (await lines.next()).value;}
const tick=()=>new Promise(resolve=>setImmediate(resolve));
async function until(test){
  const end=Date.now()+3000;
  while(!test()){if(Date.now()>end)throw Error('Timed out awaiting browser state');await tick();}
}
function storage(){
  const data=new Map();
  return {getItem:key=>data.get(key)??null,setItem:(key,v)=>data.set(key,v),removeItem:key=>data.delete(key)};
}
function idb(records){
  return {open(){
    const open={result:{transaction(){
      const tx={objectStore:()=>({
        get(key){const r={};queueMicrotask(()=>{r.result=records.get(key);r.onsuccess();tx.oncomplete();});return r;},
        put:(value,key)=>records.set(key,value),delete:key=>records.delete(key)
      })};return tx;
    }}};
    queueMicrotask(()=>open.onsuccess());return open;
  }};
}
function dom(html){
  const nodes=new Map();
  const add=key=>{
    const el={hidden:false,disabled:false,value:'',textContent:'',focus(){},getContext(){return null;},setAttribute(){},
      classList:{toggle(){}},replaceChildren(){},append(){},set innerHTML(value){
        this.markup=value;
        for(const id of this.childrenIds||[])nodes.delete(id);
        this.childrenIds=[...value.matchAll(/ id="([^"]+)"/g)].map(m=>m[1]);this.childrenIds.forEach(add);
      }};
    nodes.set(key,el);
  };
  for(const m of html.matchAll(/ id="([^"]+)"/g))add(m[1]);
  return {hidden:true,addEventListener(){},removeEventListener(){},createElement:()=>({append(){}}),getElementById:id=>nodes.get(id)||null};
}
const records=new Map([['paired',{peer:'legacy'}]]);
const localTab=storage(), publicTab=storage();
let wlan=true, next='', confirmed=false, peer,check,proof,receipt,displayed;
async function fetchLocal(url,opts={}){
  assert.equal(url,'/api/messages');
  assert(wlan,'Pairing must stay on the local network');
  if(!opts.body)return Response.json({count:Number(confirmed),capacity:4});
  assert.equal(opts.headers['X-Matrix-Control'],'1');
  const body=Object.fromEntries(opts.body);
  if(body.action==='invite')return Response.json({token});
  assert.equal(body.token,token);
  if(body.action==='start'){
    [peer,check,proof,receipt]=(await deviceLine(body.public)).split(' ');
    return Response.json({peer});
  }
  assert.equal(body.action,'confirm');assert.equal(body.code,undefined);
  if(body.proof!==proof)return Response.json({reason:'code',error:'Code incorrect.'},{status:403});
  confirmed=true;return Response.json({receipt});
}
async function fetchPublic(url,opts){
  assert(!wlan,'Sending must also work away from the home network');
  assert.match(url,/^https:\/\/ntfy\.sh\/espmat-[a-f0-9]{32}\?firebase=no$/);
  assert(!opts.body.includes('Bonjour'));displayed=await deviceLine(opts.body);
  return Response.json({id:'received'});
}
function visit(url,{db=records,tab}={}){
  const address=new URL(url), isLocal=address.origin===local;
  const document=dom(isLocal?device:home);
  next='';
  const location={origin:address.origin,pathname:address.pathname,hash:address.hash,replace(value){next=value;}};
  const context={...cryptoHelpers,document,location,history:{replaceState(_a,_b,path){location.hash=new URL(path,url).hash;}},
    sessionStorage:tab||(isLocal?localTab:publicTab),localStorage:storage(),indexedDB:idb(db),
    navigator:{},window:{addEventListener(){},removeEventListener(){}},URL,URLSearchParams,TextEncoder,AbortSignal,clearTimeout,setTimeout,
    fetch:isLocal?fetchLocal:fetchPublic};
  vm.runInNewContext(isLocal?radioScript:phoneScript,context);
  return id=>document.getElementById(id);
}

try{
  assert.doesNotMatch(home.split('<body>')[1],/message|associer|wi-fi|ntfy|192\.168|<form/i);
  let el=visit(site);await tick();
  assert(!el('send') && !el('continue') && !records.has('identity'));
  // A copied return link alone should not enroll or reveal the form.
  el=visit(site+'#valide?token='+token+'&receipt=arbitrary');await tick();
  assert(!el('send') && !records.has('pairedV2'));
  el=visit(local+'/radio#messages');await until(()=>el('msg-status').textContent.includes('Aucun'));
  await el('msg-add').onclick();
  assert.equal(new URL(next).origin,new URL(site).origin);
  el=visit(next);await until(()=>el('continue'));
  await el('continue').onclick({currentTarget:el('continue')});
  assert.equal(new URL(next).origin,local);
  el=visit(next);await until(()=>next.includes('#repere?'));
  el=visit(next);await until(()=>el('verify'));
  assert.equal(el('repere').textContent,check);assert(!records.has('pairedV2'));
  el('pin').value='123456';await el('verify').onsubmit({preventDefault(){}});
  el=visit(next);await until(()=>next.includes('#ressaisir?'));
  el=visit(next);await until(()=>el('verify'));assert.match(el('hint').textContent,/incorrect/);
  el('pin').value=pin;await el('verify').onsubmit({preventDefault(){}});
  const validRequest=next;
  el=visit(validRequest,{tab:storage()});await until(()=>el('msg-error').textContent);
  assert(!confirmed);
  el=visit(validRequest);await until(()=>next.includes('#valide?'));
  const goodReturn=next;
  const bogus=new URL(goodReturn);bogus.hash='valide?token='+token+'&receipt=wrong';
  el=visit(bogus);await until(()=>el('reason'));assert(!records.has('pairedV2'));
  el=visit(goodReturn);await until(()=>el('send-form')?.onsubmit && el('forget')?.onclick);assert(records.has('pairedV2'));
  wlan=false;el=visit(site,{tab:storage()});await until(()=>el('send-form')?.onsubmit && el('forget')?.onclick);
  el('message').value='Bonjour du téléphone';el('seconds').value='3600';el('letter-body').value='Le point de rendez-vous.';
  await el('send-form').onsubmit({preventDefault(){}});
  assert.equal(displayed,'3600 Bonjour du téléphone |'+Buffer.from('Le point de rendez-vous.').toString('base64'));
  const visitor=visit(site,{db:new Map(),tab:storage()});await tick();assert(!visitor('send'));
  await el('forget').onclick();assert(!el('send'));assert(!records.has('pairedV2'));
}finally{native.stdin.end();}
assert.equal((await ended)[0],0);
console.log('Browser enrollment on two origins, code retry, confirmed persistence, neutral visitor and remote delivery passed.');
