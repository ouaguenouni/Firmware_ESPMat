import assert from 'node:assert/strict';
import {spawn} from 'node:child_process';
import {createInterface} from 'node:readline';
import {once} from 'node:events';
import {generatePhoneKey,publicLine,mailbox,encryptLetter,encryptQuery,openReceipt} from '../docs/message-crypto.mjs';
import {accept,addLetter,bindBox,current,disableReply,forgetBox,handlePush,historyFor,poll,statusLabel,subscribeReply} from '../docs/courrier.mjs';

const base=1700000000123, hour=3600000;
let clock=base;
Date.now=()=>clock;
const peer=spawn(process.argv[2],[String(Math.floor(base/1000))],{stdio:['pipe','pipe','inherit']});
const lines=createInterface({input:peer.stdout})[Symbol.asyncIterator](), ended=once(peer,'exit');
async function native(input){peer.stdin.write(input+'\n');return (await lines.next()).value;}
const db=new Map();
globalThis.indexedDB={open(){
  const request={result:{transaction(){
    const tx={abort(){queueMicrotask(()=>tx.onabort());},objectStore(){return {
      get(key){const r={};queueMicrotask(()=>{r.result=structuredClone(db.get(key));r.onsuccess();tx.oncomplete();});return r;},
      put(value,key){db.set(key,structuredClone(value));},delete(key){db.delete(key);}
    };}};return tx;
  }}};
  queueMicrotask(()=>request.onsuccess());return request;
}};
try{
  const phone=await generatePhoneKey(),[peerKey]=String(await native(await publicLine(phone))).split(' ');
  const box=await mailbox(phone,peerKey),other=await mailbox(await generatePhoneKey(),peerKey);
  const topics=await native('TOPICS');
  assert.equal(box.statusTopic,'espmat-status-'+topics.slice(0,32));assert.equal(box.replyTopic,'espmat-reply-'+topics.slice(32));
  const body='Rendez-vous\nprès de la fenêtre.';
  const wire=await encryptLetter(box.aes,'À table !',body,3600,base);
  assert(!wire.includes(body));assert.notEqual(wire,await encryptLetter(box.aes,'À table !',body,3600,base));
  assert.equal(await native('AT '+(base+hour-1)+' '+wire),'3600 À table ! |'+Buffer.from(body).toString('base64'));
  for(const [now,msg] of [[base+hour,wire],[base+hour+500,wire],[base-10001,wire],[base,wire.slice(0,-4)+'AAAA'],[base,wire.replace('M3.','Q3.')]]){
    assert.equal(await native('AT '+now+' '+msg),'-');
  }
  assert.equal(await native('AT '+base+' '+await encryptLetter(other.aes,'Autre','',3600,base)),'-');
  for(const args of [['','',60],['abc','',3601],['abc','',4],['abc','é'.repeat(449),60],['A\nB','',60],['A','C\0D',60]]){
    await assert.rejects(encryptLetter(box.aes,...args,base));
  }
  const full=await encryptLetter(box.aes,'s'.repeat(120),'a'.repeat(896),3600,base);
  assert((await native('AT '+base+' '+full)).startsWith('3600 '+'s'.repeat(120)+' |'));
  const query=await encryptQuery(box.aes,[base,base+1],base);
  assert.equal(await native('AT '+(base+119999)+' '+query),[base,base,base+1].join(' '));
  assert.equal(await native('AT '+(base+120001)+' '+query),'-');
  await bindBox(box);const sent=await addLetter(box.topic,'À table !',3600);
  assert.equal(sent.id,base);assert.equal(statusLabel(sent,base+hour-1),'En attente de réception');
  const delivered=await native('ACK '+base+' 1 '+(base+1000));
  const read=await native('ACK '+base+' 2 '+(base+2000));
  const answer=await native('ACK '+base+' 3 '+(base+4000)+' À tout de suite !');
  assert.equal(await openReceipt(other.aes,answer),null);assert.equal(await openReceipt(box.aes,wire),null);
  assert.equal(await openReceipt(box.aes,answer.slice(0,-4)+'AAAA'),null);
  const missed=await addLetter(box.topic,'À retirer',3600);assert.equal(missed.id,base+1);
  clock=base+hour+20;
  let items=await historyFor(box.topic);assert.equal(statusLabel(items[0]),'Non reçu');assert(!('subject' in items[0]));
  await accept(box,delivered);items=await historyFor(box.topic);
  assert.equal(statusLabel(items[0]),'Expiré sans lecture');assert.equal(statusLabel(items[1]),'Non reçu');
  await accept(box,await native('ACK '+missed.id+' 1 '+missed.until));assert.equal(statusLabel((await historyFor(box.topic))[1]),'Non reçu');
  await accept(box,read);await accept(box,delivered);assert.equal(statusLabel((await historyFor(box.topic))[0]),'Lu');

  const calls=[],notices=[],endpoint='https://fcm.googleapis.com/example-for-local-test';
  let raw=delivered,unsubscribed=false;
  const sub={endpoint,toJSON:()=>({endpoint,keys:{auth:'test',p256dh:'test'}}),unsubscribe:async()=>{unsubscribed=true;}};
  const registration={scope:'https://example.test/app/',pushManager:{getSubscription:async()=>sub},showNotification:async(title,opts)=>notices.push({title,...opts})};
  Object.defineProperty(globalThis,'navigator',{configurable:true,value:{serviceWorker:{getRegistration:async()=>registration}}});
  globalThis.fetch=async(url,opts={})=>{
    if(url.includes('/raw?'))return new Response(raw);
    calls.push({url,opts});return Response.json({success:true});
  };
  await subscribeReply(box,registration);
  assert.deepEqual(JSON.parse(calls[0].opts.body),{endpoint,auth:'test',p256dh:'test',topics:[box.replyTopic]});
  await handlePush(registration,{event:'message',message:{topic:box.statusTopic,message:delivered}});
  await handlePush(registration,{event:'message',message:{topic:box.replyTopic,message:read}});
  assert.equal(notices.length,0);
  await accept(box,answer); // Foreground polling can win the race with a notification.
  const payload={event:'message',message:{topic:box.replyTopic,message:answer}};
  await handlePush(registration,payload);await handlePush(registration,payload);
  assert.equal(notices.length,1);assert(!JSON.stringify(notices).includes('À tout de suite'));
  assert.equal(notices[0].data.id,base);assert.equal((await historyFor(box.topic))[0].reply,'À tout de suite !');
  clock=base+24*hour;await poll(box,43200);
  const request=calls.find(c=>typeof c.opts.body==='string' && c.opts.body.startsWith('Q3.'));
  assert(request);assert.equal(await native('AT '+clock+' '+request.opts.body),clock+' '+missed.id);
  const delayed=await native('ACK '+missed.id+' 2 '+(missed.until-1));
  raw='S3.'+delayed+','+delivered;await poll(box,30);
  assert.equal(statusLabel((await historyFor(box.topic))[1]),'Lu');
  await disableReply(box);assert(unsubscribed);assert.equal(calls.at(-1).opts.method,'DELETE');
  await forgetBox(box.topic);assert.equal(await current(),undefined);
}finally{peer.stdin.end();}
assert.equal((await ended)[0],0);
console.log('Letters, one-hour cutoff, reboot, delayed encrypted receipts, reply-only notifications and catch-up passed.');
