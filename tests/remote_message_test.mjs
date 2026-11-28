import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import { once } from 'node:events';
import { generateKeyPairSync } from 'node:crypto';
import { createInterface } from 'node:readline';
import { publicLine, derive, seal } from '../tools/matrice.mjs';

const privateKey=()=>generateKeyPairSync('ec',{namedCurve:'prime256v1'}).privateKey;
const sender=privateKey(), now=1700000000, stamp=now*1000;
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
  const [peer,check]=(await roundtrip(publicLine(sender))).split(' ');
  const keys=derive(sender,peer);assert.equal(keys.check,check);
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
