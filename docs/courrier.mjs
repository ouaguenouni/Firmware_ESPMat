import {encryptQuery,openReceipt} from './message-crypto.mjs?v=3';

const endpoint='https://ntfy.sh';
let database;
function openDatabase(){
  if(!database)database=new Promise((resolve,reject)=>{
    const req=indexedDB.open('acacias-courrier',1);
    req.onupgradeneeded=()=>req.result.createObjectStore('mail');
    req.onerror=()=>{database=null;reject(req.error);};
    req.onsuccess=()=>resolve(req.result);
  });
  return database;
}
async function change(key,fn){
  const db=await openDatabase();
  return new Promise((resolve,reject)=>{
    const tx=db.transaction('mail',fn?'readwrite':'readonly'),store=tx.objectStore('mail'),r=store.get(key);
    let result,failure;
    r.onsuccess=()=>{
      try{
        result=fn?fn(r.result):r.result;
        if(fn){if(result===null)store.delete(key);else store.put(result,key);}
      }catch(e){failure=e;tx.abort();}
    };
    tx.oncomplete=()=>resolve(result);tx.onabort=()=>reject(failure||tx.error||Error('Stockage indisponible.'));
  });
}
export const current=()=>change('mailbox');
export async function bindBox(box){
  await change('mailbox',old=>old?.box.topic===box.topic?{...old,box}:{box,enabled:false,last:0,letters:[]});
}
export async function forgetBox(topic){
  await change('mailbox',old=>old?.box.topic===topic?null:old||null);
}
function matching(state,topic){
  if(!state || state.box.topic!==topic)throw Error('L’association de cet appareil a changé.');
  return state;
}
function prune(state,now){
  for(const item of state.letters)if(now>=item.until)delete item.subject;
  state.letters=state.letters.filter(item=>item.until>now-7*86400000);
}
export async function addLetter(topic,subject,seconds){
  let item;
  await change('mailbox',state=>{
    matching(state,topic);const now=Date.now();prune(state,now);
    if(state.letters.length>=64){const i=state.letters.findIndex(row=>row.until<=now);if(i<0)throw Error('Trop de messages en attente.');state.letters.splice(i,1);}
    const id=Math.max(now,state.last+1);state.last=id;
    item={id,until:id+seconds*1000,subject,kind:0};state.letters.push(item);return state;
  });return item;
}
export async function setSending(topic,id,failed){
  await change('mailbox',state=>{
    const item=matching(state,topic).letters.find(m=>m.id===id);
    if(item && !item.kind)item.failed=failed;
    return state;
  });
}
export function statusLabel(item,now=Date.now()){
  if(item.kind===3)return 'Réponse reçue';
  if(item.kind===2)return 'Lu';
  if(item.kind===1)return now>=item.until?'Expiré sans lecture':'Reçu par la boîte';
  if(now>=item.until)return 'Non reçu';
  return item.failed?'Envoi refusé':'En attente de réception';
}
export function validReceipt(item,ack){
  return Boolean(item && ack && ack.id===item.id && ack.at>=item.id-10000 && ack.at<item.until &&
    ack.kind>=1 && ack.kind<=3 && Number.isInteger(ack.kind));
}
export async function accept(box,wire,forPush=false){
  const ack=await openReceipt(box.aes,wire);if(!ack || (forPush && ack.kind!==3))return null;
  let notification;
  await change('mailbox',state=>{
    matching(state,box.topic);prune(state,Date.now());
    const item=state.letters.find(row=>row.id===ack.id);
    if(!validReceipt(item,ack))return state;
    if(ack.kind>item.kind){item.kind=ack.kind;item.at=ack.at;delete item.failed;if(ack.kind===3)item.reply=ack.reply;}
    if(forPush && state.enabled && !item.notified){item.notified=true;notification=item.id;}
    return state;
  });return notification;
}
export async function historyFor(topic){
  const state=await current();matching(state,topic);
  const now=Date.now();
  if(state.letters.some(m=>(m.subject!==undefined && now>=m.until)||m.until<=now-7*86400000)){
    const clean=await change('mailbox',s=>{matching(s,topic);prune(s,now);return s;});return clean.letters;
  }
  return state.letters;
}
export async function poll(box,sinceSeconds){
  const path=box.statusTopic+','+box.replyTopic+'/raw?poll=1&since='+Math.min(43200,Math.max(15,Math.ceil(sinceSeconds)))+'s';
  const res=await fetch(endpoint+'/'+path,{cache:'no-store',credentials:'omit',referrerPolicy:'no-referrer',signal:AbortSignal.timeout(12000)});
  if(!res.ok)throw Error('Le suivi reprendra à la prochaine connexion.');
  for(const line of (await res.text()).split('\n')){
    const packets=line.startsWith('S3.')?line.slice(3).split(',').slice(0,12):[line];
    for(const packet of packets)if(packet.startsWith('R3.'))await accept(box,packet);
  }
  const now=Date.now(),state=await current();
  const ids=matching(state,box.topic).letters.filter(m=>m.kind<2 && !m.failed && now-m.until>8*3600000 &&
    now-m.until<7*86400000 && (!m.queried || now-m.queried>2*3600000)).slice(-12).map(m=>m.id);
  if(ids.length){
    const query=await encryptQuery(box.aes,ids,now);
    const answer=await fetch(endpoint+'/'+box.topic+'?firebase=no',{method:'POST',body:query,credentials:'omit',referrerPolicy:'no-referrer',signal:AbortSignal.timeout(12000)});
    if(answer.ok)await change('mailbox',s=>{for(const m of matching(s,box.topic).letters)if(ids.includes(m.id))m.queried=now;return s;});
  }
}
export function supportsPush(){
  return typeof Notification!=='undefined' && 'serviceWorker' in navigator && 'PushManager' in globalThis;
}
const knownPublicKey='BEMjM0sNxh41x0a6Lz3YaqkJ7AUhZefxsOQgw-at69i0fM1CybVBcj7-QQXf4N_tPCgFnOXdRbQ5jrSrr9Yg9Lc';
async function publicKey(){
  let key=knownPublicKey;
  try{
    const response=await fetch(endpoint+'/config.js',{cache:'no-cache',credentials:'omit',signal:AbortSignal.timeout(3500)});
    if(response.ok){const config=await response.text();key=config.match(/"web_push_public_key"\s*:\s*"([A-Za-z0-9_-]{87})"/)?.[1]||key;}
  }catch{}
  return Uint8Array.from(atob(key.replace(/-/g,'+').replace(/_/g,'/')),c=>c.charCodeAt(0));
}
async function webpush(method,body){
  const r=await fetch(endpoint+'/v1/webpush',{method,headers:{'Content-Type':'application/json'},body:JSON.stringify(body),
    credentials:'omit',redirect:'error',referrerPolicy:'no-referrer',signal:AbortSignal.timeout(12000)});
  if(!r.ok)throw Error('Le service de notification a refusé la demande. Réessaie dans un moment.');
}
export async function subscribeReply(box,registration){
  let sub=await registration.pushManager.getSubscription();
  if(!sub)sub=await registration.pushManager.subscribe({userVisibleOnly:true,applicationServerKey:await publicKey()});
  const {endpoint,keys}=sub.toJSON();
  await webpush('POST',{endpoint,auth:keys.auth,p256dh:keys.p256dh,topics:[box.replyTopic]});
  await change('mailbox',s=>{matching(s,box.topic);s.enabled=true;s.renewed=Date.now();return s;});
}
export async function disableReply(box){
  await change('mailbox',s=>{matching(s,box.topic);s.enabled=false;return s;});
  if(!('serviceWorker' in navigator))return;
  const reg=await navigator.serviceWorker.getRegistration();
  const sub=await reg?.pushManager?.getSubscription();if(!sub)return;
  try{await sub.unsubscribe();}finally{await webpush('DELETE',{endpoint:sub.endpoint}).catch(()=>{});}
}
export async function handlePush(registration,payload){
  const state=await current();if(!state?.enabled)return;
  if(payload?.event==='subscription_expiring'){await subscribeReply(state.box,registration);return;}
  const message=payload?.message;
  if(payload?.event!=='message' || message?.topic!==state.box.replyTopic)return;
  const id=await accept(state.box,message.message,true);
  if(!id)return;
  try{
    await registration.showNotification('Acacias',{body:'On t’a répondu.',tag:'acacias-'+id,icon:new URL('icon-192.png',registration.scope).href,data:{id}});
  }catch(err){
    await change('mailbox',s=>{if(s?.box.topic===state.box.topic){const item=s.letters.find(m=>m.id===id);if(item)delete item.notified;}return s||null;});
    throw err;
  }
}
