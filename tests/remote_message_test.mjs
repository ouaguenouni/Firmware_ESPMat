import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import { once } from 'node:events';
import { generateKeyPairSync } from 'node:crypto';
import { createInterface } from 'node:readline';
import { publicLine, derive, seal, pairingTag } from '../tools/matrice.mjs';
import * as android from '../docs/message-crypto.mjs';

const privateKey=()=>generateKeyPairSync('ec',{namedCurve:'prime256v1'}).privateKey;
const sender=privateKey(), now=1700000000, stamp=now*1000;
const token='0123456789abcdef0123456789abcdef', pin='057921';
const native=spawn(process.argv[2],[String(now)],{stdio:['pipe','pipe','inherit']});
const exit=once(native,'exit');
const reader=createInterface({input:native.stdout})[Symbol.asyncIterator]();
async function roundtrip(line){
  native.stdin.write(line+'\n');
  const reply=await reader.next();
  assert.equal(reply.done,false);
  return reply.value;
}
try {
  const [peer,check,proof,receipt]=(await roundtrip(publicLine(sender))).split(' ');
  const keys=derive(sender,peer);assert.equal(keys.check,check);
  assert.equal(pairingTag(keys.aes,token,pin),proof);
  assert.equal(pairingTag(keys.aes,token),receipt);
  assert.notEqual(pairingTag(keys.aes,token,'057922'),proof);
  assert.notEqual(pairingTag(keys.aes,token.slice(1)+'0',pin),proof);
  assert.notEqual(proof,receipt);
  const different=derive(privateKey(),peer);
  const text='À table !',packet=seal(keys.aes,text,20,stamp);
  const corrupted=Buffer.from(packet,'base64');corrupted[15]^=2;
  for(const bad of [corrupted.toString('base64'),'défectueux',seal(different.aes,text,20,stamp),
    seal(keys.aes,text,20,stamp-121000),seal(keys.aes,text,20,stamp+11000)])assert.equal(await roundtrip(bad),'-');
  assert.equal(await roundtrip(packet),'20 '+text);assert.equal(await roundtrip(packet),'-');
  assert.equal(await roundtrip(seal(keys.aes,'Deuxième message',120,stamp+1)),'120 Deuxième message');
  assert.equal(await roundtrip(packet),'-');
  assert.equal(await roundtrip(seal(keys.aes,'x'.repeat(120),5,stamp+10)),'5 '+'x'.repeat(120));
  for(const [value,time] of [['',20],['  ',20],['é'.repeat(61),20],['abc\ndef',30],['x',4],['x',121]])
    assert.throws(()=>seal(keys.aes,value,time,stamp));
  assert.throws(()=>derive(sender,'clé invalide'));
}finally{native.stdin.end();}
assert.equal((await exit)[0],0);
console.log('Remote messages: OpenSSH public key, ECDH, fingerprint, authenticated text, expiry and replay tests passed.');

const phone=await android.generatePhoneKey();
assert.equal(phone.privateKey.extractable,false);
await assert.rejects(crypto.subtle.exportKey('jwk',phone.privateKey));
const radio=spawn(process.argv[2],[String(now)],{stdio:['pipe','pipe','inherit']});
const finished=once(radio,'exit'), output=createInterface({input:radio.stdout})[Symbol.asyncIterator]();
try {
  radio.stdin.write(await android.publicLine(phone)+'\n');
  const [peer,check,proof,receipt]=(await output.next()).value.split(' '), box=await android.mailbox(phone,peer);
  assert.equal(box.check,check);
  assert.equal(await android.pairingTag(box.mac,token,pin),proof);
  assert.equal(await android.pairingTag(box.mac,token),receipt);
  assert.equal(box.aes.extractable,false);
  const packet=await android.encryptMessage(box.aes,'Coucou depuis Android !',25,stamp);
  radio.stdin.write(packet+'\n'+packet+'\n');
  assert.equal((await output.next()).value,'25 Coucou depuis Android !');assert.equal((await output.next()).value,'-');
  await assert.rejects(android.encryptMessage(box.aes,'é'.repeat(61),20,stamp));
}finally{radio.stdin.end();}
assert.equal((await finished)[0],0);
console.log('Android Web Crypto: non-exportable private key and firmware end-to-end delivery passed.');
