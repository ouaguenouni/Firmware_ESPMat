const assert=require('node:assert/strict'),vm=require('node:vm'),fs=require('node:fs');
const html=fs.readFileSync('web/box.html','utf8'),script=html.match(/<script>([\s\S]*?)<\/script>/)[1];
let now=1700000000000,online=true,sequence=0,theme='motel',displayOn=true,brightness='30',stored,answer;
const nodes=new Map(),timers=new Map();
function element(){
  return {value:'',hidden:false,textContent:'',children:[],attrs:{},
    setAttribute(k,v){this.attrs[k]=v;},append(...els){for(const e of els){e.parent=this;this.children.push(e);}},
    remove(){this.parent.children=this.parent.children.filter(x=>x!==this);},replaceChildren(){this.children=[];},
    get childElementCount(){return this.children.length;}
  };
}
for(const m of html.matchAll(/ id="([^"]+)"/g))nodes.set(m[1],element());
const el=id=>nodes.get(id), document={hidden:true,getElementById:el,createElement:element,addEventListener(){}};
const location={origin:'http://radio.test',hash:'',pathname:'/'};
async function request(path,opts){
  if(!online)throw Error('Hors ligne');
  const post=opts.method==='POST',fields=Object.fromEntries(opts.body||[]);
  if(post)assert.equal(opts.headers['X-Matrix-Control'],'1');
  if(path==='/api/messages')return Response.json({count:1,capacity:4});
  if(path==='/api/radio')return Response.json({version:'1.5.5',layout:theme,displayOn,brightness,spotify:{linked:true}});
  if(path==='/api/theme'){theme=fields.id;return Response.json({ok:true});}
  if(path==='/api/display/power'){assert.match(fields.on,/^[01]$/);displayOn=fields.on==='1';return Response.json({ok:true});}
  if(path==='/api/display'){brightness=fields.brightness;return Response.json({ok:true});}
  const row=stored && now<stored.until?stored:null;
  if(path==='/api/inbox')return Response.json({now,messages:row?[{slot:0,id:row.id,until:row.until,subject:row.subject}]:[]});
  if(!row||!post||fields.id!==String(row.id)||fields.slot!=='0')return Response.json({error:'Expiré'},{status:410});
  if(path==='/api/inbox/open')return Response.json({...row,now});
  assert.equal(path,'/api/inbox/read');answer=fields.reply;stored=null;return Response.json({ok:true});
}
const storage={getItem(){return null;},setItem(){},removeItem(){}};
const ctx=vm.createContext({document,window:{addEventListener(){}},location,history:{replaceState(){location.hash='';}},
  sessionStorage:storage,localStorage:storage,performance:{now:()=>now},URL,URLSearchParams,TextEncoder,fetch:request,
  setTimeout:(fn,ms)=>{const id=++sequence;timers.set(id,{fn,at:now+ms});return id;},clearTimeout:id=>timers.delete(id)});
const run=source=>vm.runInContext(source,ctx),tick=()=>new Promise(r=>setImmediate(r));
async function advance(to){now=to;for(const [id,t] of [...timers])if(t.at<=now){timers.delete(id);t.fn();}await tick();}
async function demo(){
  stored={id:now,until:now+3600000,subject:'À table',body:'Le texte long\net sa deuxième ligne.'};
  await run('inbox()');assert.equal(el('letters').children.length,1);
  assert.equal(el('letters').children[0].children[0].textContent,'À table');
  assert.equal(el('full').textContent,'');await el('letters').children[0].onclick();
  assert.equal(el('full').textContent,stored.body);assert.equal(el('reader').hidden,false);return stored.until;
}
(async()=>{
  run(script);await run('refresh()');assert(!el('home').hidden && el('settings').hidden);
  for(const id of ['alpin','abribus','orbite','motel']){await el(id).onclick();assert.equal(el(id).attrs['aria-pressed'],'true');}
  el('gear').onclick();assert.equal(el('settings').hidden,false);
  const power=el('display-power');
  assert.equal(power.textContent,'Éteindre l’écran');
  await power.onclick();assert.equal(displayOn,false);assert.equal(power.textContent,'Rallumer l’écran');
  el('light').value='60';await el('screen').onsubmit({preventDefault(){}});
  await run('refresh()');assert.equal(power.textContent,'Rallumer l’écran');assert.equal(brightness,'60');
  online=false;await power.onclick();assert.equal(power.textContent,'Rallumer l’écran');assert.equal(power.disabled,false);
  online=true;await power.onclick();assert.equal(displayOn,true);assert.equal(power.textContent,'Éteindre l’écran');
  el('back').onclick();
  const end=await demo();online=false;await advance(end-1);assert.equal(el('reader').hidden,false);
  await advance(end);assert(el('reader').hidden && el('inbox').hidden);assert.equal(el('full').textContent,'');assert.equal(el('subject').textContent,'');
  online=true;await demo();el('reply').value='Bien reçu !';el('reply').oninput();assert.equal(el('ack').textContent,'Répondre et retirer');
  await el('answer').onsubmit({preventDefault(){}});await tick();assert.equal(answer,'Bien reçu !');assert(el('reader').hidden && el('inbox').hidden);
  await demo();await el('answer').onsubmit({preventDefault(){}});await tick();assert.equal(answer,'');assert(el('reader').hidden);
  console.log('Four dials, display power and brightness, local reading, reply, acknowledgment and exact offline expiry passed.');
})().catch(e=>{console.error(e);process.exitCode=1;});
