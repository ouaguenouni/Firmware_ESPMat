const utf8 = new TextEncoder();
const domain = utf8.encode('ESPMat messages v1');
const sshType = 'ecdsa-sha2-nistp256';
const join = (...parts) => new Uint8Array(parts.flatMap(part => Array.from(part)));
const b64 = bytes => btoa(String.fromCharCode(...new Uint8Array(bytes)));
const hex = bytes => Array.from(bytes, n=>n.toString(16).padStart(2,'0')).join('');

function sshString(bytes) {
  const length = new Uint8Array(4);
  new DataView(length.buffer).setUint32(0, bytes.length);
  return join(length, bytes);
}
export function generatePhoneKey() {
  return crypto.subtle.generateKey({name:'ECDH', namedCurve:'P-256'}, false, ['deriveBits']);
}
export async function publicLine(pair) {
  const point = new Uint8Array(await crypto.subtle.exportKey('raw',pair.publicKey));
  const wire = join(sshString(utf8.encode(sshType)), sshString(utf8.encode('nistp256')), sshString(point));
  return sshType + ' ' + b64(wire);
}
export async function mailbox(pair, peerText) {
  const peer = peerText.trim();
  if (!/^[A-Za-z0-9+/]{87}=$/.test(peer)) throw Error('La clé publique de la matrice est incomplète.');
  const radio = Uint8Array.from(atob(peer), value=>value.charCodeAt(0));
  if (radio[0]!==4 || b64(radio)!==peer) throw Error('La clé publique de la matrice est invalide.');
  const algorithm = {name:'ECDH',namedCurve:'P-256'};
  let remote;
  try { remote = await crypto.subtle.importKey('raw', radio, algorithm, false, []); }
  catch { throw Error('La clé publique de la matrice est invalide.'); }
  const sender = new Uint8Array(await crypto.subtle.exportKey('raw',pair.publicKey));
  const shared = await crypto.subtle.deriveBits({name:'ECDH',public:remote},pair.privateKey,256);
  const material = await crypto.subtle.importKey('raw',shared,'HKDF',false,['deriveBits']);
  const raw = await crypto.subtle.deriveBits({name:'HKDF',hash:'SHA-256',salt:domain,info:join(sender,radio)},material,256);
  const mac = await crypto.subtle.importKey('raw',raw,{name:'HMAC',hash:'SHA-256'},false,['sign']);
  const ids = new Uint8Array(await crypto.subtle.sign('HMAC',mac,utf8.encode('mailbox')));
  const aes = await crypto.subtle.importKey('raw',raw,'AES-GCM',false,['encrypt']);
  return {aes,mac,topic:'espmat-'+hex(ids.subarray(0,16)),check:hex(ids.subarray(16,19)).toUpperCase()};
}
export async function pairingTag(mac,token,pin){
  const label=pin===undefined?'ESPMat accepted v2 '+token:'ESPMat confirm v2 '+token+' '+pin;
  return hex(new Uint8Array(await crypto.subtle.sign('HMAC',mac,utf8.encode(label))));
}
export async function encryptMessage(aes, text, seconds, stamp=Date.now()) {
  const content=utf8.encode(text);
  if (!text.trim() || /[\u0000-\u001f\u007f]/u.test(text) || content.length>120)
    throw Error('Écris un message sur une ligne, dans la limite de 120 octets.');
  if (!Number.isInteger(seconds) || seconds<5 || seconds>120) throw Error('Choisis une durée de 5 à 120 secondes.');
  const header = new DataView(new ArrayBuffer(10));
  header.setBigUint64(0,BigInt(stamp));header.setUint16(8,seconds);
  const iv=crypto.getRandomValues(new Uint8Array(12));
  const cipher=await crypto.subtle.encrypt({name:'AES-GCM',iv,additionalData:domain,tagLength:128},
    aes,join(new Uint8Array(header.buffer),content));
  return b64(join(iv,new Uint8Array(cipher)));
}
