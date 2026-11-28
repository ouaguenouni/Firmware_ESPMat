#!/usr/bin/env node
import { createCipheriv, createHmac, createPrivateKey, createPublicKey, diffieHellman, generateKeyPairSync, hkdfSync, randomBytes } from 'node:crypto';
import { mkdirSync, readFileSync, writeFileSync, renameSync, realpathSync } from 'node:fs';
import { homedir } from 'node:os';
import { dirname, join } from 'node:path';
import { createInterface } from 'node:readline/promises';
import { fileURLToPath } from 'node:url';

const domain = 'ESPMat messages v1';
const dir = process.env.ESPMAT_CONFIG_DIR || join(homedir(), '.config', 'espmat');
const privatePath = join(dir, 'ordinateur.pem'), peerPath = join(dir, 'matrice.pub');
const algorithm = 'ecdsa-sha2-nistp256';

function sshString(value) {
  const bytes = Buffer.from(value), length = Buffer.alloc(4);
  length.writeUInt32BE(bytes.length);
  return Buffer.concat([length, bytes]);
}
function pointOf(key) {
  const { x, y } = createPublicKey(key).export({ format: 'jwk' });
  return Buffer.concat([Buffer.from([4]), Buffer.from(x, 'base64url'), Buffer.from(y, 'base64url')]);
}
export function publicLine(privateKey) {
  const wire = Buffer.concat([sshString(algorithm), sshString('nistp256'), sshString(pointOf(privateKey))]);
  return algorithm + ' ' + wire.toString('base64');
}
function computerKey(create) {
  try { return createPrivateKey(readFileSync(privatePath)); }
  catch (e) { if (e.code !== 'ENOENT') throw e; }
  if (!create) throw Error('Associe cet ordinateur à la matrice une première fois.');
  mkdirSync(dir, { recursive: true, mode: 0o700 });
  const { privateKey } = generateKeyPairSync('ec', { namedCurve: 'prime256v1' });
  try {
    writeFileSync(privatePath, privateKey.export({ format:'pem', type:'sec1' }), { flag:'wx', mode:0o600 });
    return privateKey;
  } catch(e) { if (e.code==='EEXIST') return computerKey(false); throw e; }
}
export function derive(privateKey, peer) {
  if (!/^[A-Za-z0-9+/]{87}=$/.test(peer)) throw Error('Clé de la matrice invalide. Copie toute la réponse de la radio.');
  const point = Buffer.from(peer, 'base64');
  if (point.length!==65 || point[0]!==4 || point.toString('base64')!==peer) throw Error('Clé P-256 de la matrice invalide.');
  const publicKey = createPublicKey({format:'jwk', key:{kty:'EC', crv:'P-256',
    x:point.subarray(1,33).toString('base64url'), y:point.subarray(33).toString('base64url')}});
  const secret = diffieHellman({privateKey, publicKey});
  const aes = Buffer.from(hkdfSync('sha256',secret,domain,Buffer.concat([pointOf(privateKey),point]),32));
  const ids = createHmac('sha256',aes).update('mailbox').digest();
  return { aes, topic:'espmat-'+ids.subarray(0,16).toString('hex'), check:ids.subarray(16,19).toString('hex').toUpperCase() };
}
export function seal(aes, text, seconds, stamp=Date.now()) {
  if (!text.trim() || /[\u0000-\u001f\u007f]/u.test(text) || Buffer.byteLength(text)>120)
    throw Error('Écris de 1 à 120 octets de texte sur une ligne.');
  if (!Number.isInteger(seconds) || seconds<5 || seconds>120) throw Error('La durée doit être comprise entre 5 et 120 secondes.');
  const header=Buffer.alloc(10);header.writeBigUInt64BE(BigInt(stamp));header.writeUInt16BE(seconds,8);
  const nonce=randomBytes(12), cipher=createCipheriv('aes-256-gcm',aes,nonce);
  cipher.setAAD(Buffer.from(domain));
  return Buffer.concat([nonce,cipher.update(Buffer.concat([header,Buffer.from(text)])),cipher.final(),cipher.getAuthTag()]).toString('base64');
}
function savePeer(peer) {
  const temp=join(dirname(peerPath),'.peer-'+randomBytes(8).toString('hex'));
  writeFileSync(temp,peer+'\n',{flag:'wx',mode:0o600});renameSync(temp,peerPath);
}
function currentPeer() {
  try { return readFileSync(peerPath,'utf8').trim(); }
  catch(e){if(e.code==='ENOENT')throw Error('Termine l’association avec « matrice associer » ou « matrice lier ».');throw e;}
}
async function localRequest(origin,fields){
  const r=await fetch(new URL('/api/messages',origin),{method:'POST',redirect:'error',signal:AbortSignal.timeout(10000),
    headers:{'X-Matrix-Control':'1'},body:new URLSearchParams(fields)});
  if(r.status===404)throw Error('Installe d’abord le firmware 1.2.0 ou plus récent sur la matrice.');
  const body=await r.json();if(!r.ok)throw Error(body.error||'Association impossible.');return body;
}
const usage = `matrice associer http://ADRESSE-DE-LA-MATRICE
matrice "À table !"
matrice --duree 30 "J’arrive"

Association depuis le téléphone : « matrice cle » donne la clé publique à copier dans
la page /radio, puis « matrice lier CLE-DE-LA-MATRICE » affiche le repère à comparer sur l’écran.`;
async function main(args) {
  if(!args.length || args[0]==='--help' || args[0]==='-h'){console.log(usage);return;}
  if(args[0]==='cle'){
    const line=publicLine(computerKey(true));
    if(args[1]==='--lien'){
      const url=new URL('/radio',args[2]);url.hash='messages?'+new URLSearchParams({cle:line});
      console.log(url.href);
    }else console.log(line);
    return;
  }
  if(args[0]==='lier'){
    const peer=(args[1]||'').trim(), keys=derive(computerKey(false),peer);
    console.log('Repère à comparer sur la matrice : '+keys.check);
    savePeer(peer);console.log('Clé publique enregistrée sur cet ordinateur. Valide le code sur la page /radio.');return;
  }
  if(args[0]==='associer'){
    if(!args[1])throw Error('Indique l’adresse locale, par exemple « matrice associer http://192.168.1.85 ».');
    const key=computerKey(true),url=new URL(args[1]);
    if(!['http:','https:'].includes(url.protocol)||url.username||url.password)throw Error('Adresse de matrice invalide.');
    const {peer}=await localRequest(url,{action:'start',public:publicLine(key)});
    const keys=derive(key,peer);
    console.log('Compare ce repère avec celui de la matrice : '+keys.check);
    const terminal=createInterface({input:process.stdin,output:process.stdout});
    let code;
    try{code=(await terminal.question('Si les repères correspondent, saisis les six chiffres affichés : ')).trim();}
    finally{terminal.close();}
    if(!/^\d{6}$/.test(code))throw Error('Association interrompue.');
    await localRequest(url,{action:'confirm',peer,code});
    savePeer(peer);console.log('Ordinateur associé. Tu peux maintenant envoyer un message depuis Internet.');return;
  }
  let seconds=20;
  if(args[0]==='--duree'){seconds=Number(args[1]);args=args.slice(2);}
  const keys=derive(computerKey(false),currentPeer()), body=seal(keys.aes,args.join(' '),seconds);
  const r=await fetch('https://ntfy.sh/'+keys.topic,{method:'POST',redirect:'error',
    headers:{'Content-Type':'text/plain','X-Firebase':'no'},body,signal:AbortSignal.timeout(12000)});
  if(!r.ok)throw Error('Le relais a refusé l’envoi (HTTP '+r.status+').');
  console.log('Message chiffré accepté par le relais · affichage prévu '+seconds+' s.');
}
if(process.argv[1] && realpathSync(process.argv[1])===fileURLToPath(import.meta.url)){
  main(process.argv.slice(2)).catch(e=>{console.error(e.message==='fetch failed'?'Connexion impossible. Vérifie le réseau et l’adresse.':e.message);process.exitCode=1;});
}
