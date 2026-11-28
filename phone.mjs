import { generatePhoneKey, publicLine, mailbox, encryptMessage } from './message-crypto.mjs';

const $ = id => document.getElementById(id);
let db, phone, active, candidate, busy=false, installPrompt;

function openStore() {
  return new Promise((resolve,reject)=>{
    const request=indexedDB.open('espmat-phone-messages',1);
    request.onupgradeneeded=()=>request.result.createObjectStore('settings');
    request.onerror=()=>reject(request.error);
    request.onsuccess=()=>resolve(request.result);
  });
}
function setting(key,value,onlyIfMissing=false) {
  return new Promise((resolve,reject)=>{
    const tx=db.transaction('settings',value===undefined?'readonly':'readwrite');
    const store=tx.objectStore('settings');
    const request=store.get(key);
    let result;
    request.onsuccess=()=>{
      result=request.result;
      if(value!==undefined && (!onlyIfMissing || result===undefined)){
        store.put(value,key);
        result=value;
      }
    };
    tx.oncomplete=()=>resolve(result);
    tx.onabort=()=>reject(tx.error || Error('Stockage du téléphone indisponible.'));
  });
}
function radioOrigin(input) {
  try {
    const value=input.trim(), url=new URL(value.includes('://')?value:'http://'+value);
    if(!['http:','https:'].includes(url.protocol) || url.username || url.password)return '';
    const host=url.hostname;
    const octets=host.split('.');
    const ipv4=octets.length===4 && octets.every(n=>/^\d{1,3}$/.test(n) && Number(n)<=255);
    const privateIp=ipv4 && /^(10\.|192\.168\.|172\.(1[6-9]|2\d|3[01])\.)/.test(host);
    return privateIp || host.endsWith('.local') ? url.origin : '';
  }catch{return '';}
}
function updateLinks() {
  const origin=radioOrigin($('address').value),radio=$('open-radio'),fw=$('firmware');
  if(!origin || !$('phone-key').value){
    radio.removeAttribute('href');fw.removeAttribute('href');radio.setAttribute('aria-disabled','true');return;
  }
  const link=new URL('/radio',origin);
  link.hash='messages?'+new URLSearchParams({cle:$('phone-key').value});
  radio.href=link.href;radio.setAttribute('aria-disabled','false');fw.href=new URL('/firmware',origin).href;
}
function showSetup(visible) {
  $('setup').hidden=!visible;$('compose').hidden=visible;$('cancel').hidden=!active;
  $('intro').textContent=visible?'Associe ce téléphone une fois sur le Wi-Fi de la matrice. Ensuite, tu pourras lui écrire même en 4G.':
    'Écris au cadran depuis le Wi-Fi ou la 4G. Il reprendra sa place après ton message.';
}
function messageText(){return $('message').value.replace(/[\r\n\t]+/g,' ').trim();}
function updateCompose() {
  const text=messageText(),count=new TextEncoder().encode(text).length;
  $('size').textContent=count+' / 120 octets';
  $('message').setCustomValidity(count>120?'Le message dépasse 120 octets.':'');
  $('send').disabled=busy || !active || !count || count>120;
}
function forgetCandidate() {
  candidate=null;$('compare').hidden=true;$('setup-error').textContent='';
}
$('address').addEventListener('input',updateLinks);
$('open-radio').addEventListener('click',e=>{
  if(!$('open-radio').hasAttribute('href')){
    e.preventDefault();$('setup-error').textContent='Saisis l’adresse IP locale ou le nom en .local de ta matrice.';$('address').focus();
  }
});
$('phone-key').onclick=e=>e.currentTarget.select();
$('copy-key').onclick=async()=>{
  try{await navigator.clipboard.writeText($('phone-key').value);$('setup-error').textContent='Clé publique copiée.';}
  catch{$('phone-key').select();$('setup-error').textContent='Appuie longuement sur la clé sélectionnée pour la copier.';}
};
$('peer').oninput=forgetCandidate;
$('check-peer').onclick=async()=>{
  forgetCandidate();
  const peer=$('peer').value.trim();
  try{
    const box=await mailbox(phone,peer);
    if($('peer').value.trim()!==peer)return;
    candidate={peer,box};$('fingerprint').textContent=box.check;$('compare').hidden=false;
    $('compare').scrollIntoView({block:'nearest'});
  }catch(e){$('setup-error').textContent=e.message;}
};
$('finish').onclick=async()=>{
  if(!candidate)return;
  try{
    const {peer,box}=candidate;
    await setting('paired',{peer,address:$('address').value.trim()});
    active=box;forgetCandidate();showSetup(false);updateCompose();
    $('delivery').textContent='Téléphone configuré.';$('message').focus();
    navigator.storage?.persist?.().catch(()=>{});
  }catch{$('setup-error').textContent='Le navigateur n’a pas enregistré la clé de la matrice.';}
};
$('settings').onclick=()=>{forgetCandidate();showSetup(true);};
$('cancel').onclick=()=>{forgetCandidate();showSetup(false);};
$('message').oninput=()=>{$('delivery').textContent='';updateCompose();};
$('send-form').onsubmit=async e=>{
  e.preventDefault();if(busy || !active)return;
  busy=true;updateCompose();$('delivery').textContent='Envoi en cours…';
  const box=active, seconds=Number($('seconds').value), text=messageText();
  try{
    const body=await encryptMessage(box.aes,text,seconds);
    const r=await fetch('https://ntfy.sh/'+box.topic+'?firebase=no',{method:'POST',body,
      headers:{'Content-Type':'text/plain;charset=UTF-8'},credentials:'omit',redirect:'error',referrerPolicy:'no-referrer',
      signal:AbortSignal.timeout(15000)});
    if(!r.ok)throw Error('Le relais a refusé le message (HTTP '+r.status+').');
    if(messageText()===text)$('message').value='';
    $('delivery').textContent='Message reçu par le relais. Affichage prévu pendant '+seconds+' secondes.';
  }catch(err){
    $('delivery').textContent=err instanceof TypeError || err.name==='TimeoutError'?
      'Le relais n’a pas confirmé l’envoi. Vérifie ta connexion Internet.':err.message;
  }finally{busy=false;updateCompose();}
};
window.addEventListener('beforeinstallprompt',e=>{
  e.preventDefault();installPrompt=e;$('install').hidden=false;
});
$('install').onclick=async()=>{
  if(!installPrompt)return;
  await installPrompt.prompt();installPrompt=null;$('install').hidden=true;
};
async function start(){
  if(!window.isSecureContext || !crypto.subtle)throw Error('Ouvre cette page en HTTPS dans Chrome sur Android.');
  db=await openStore();
  phone=await setting('identity');
  if(!phone)phone=await setting('identity',await generatePhoneKey(),true);
  $('phone-key').value=await publicLine(phone);
  const saved=await setting('paired');
  if(saved){
    try{active=await mailbox(phone,saved.peer);}
    catch{$('setup-error').textContent='Recommence l’association pour enregistrer la clé de la matrice.';}
  }
  const suggested=new URLSearchParams(location.hash.slice(1)).get('radio')||'';
  $('address').value=radioOrigin(suggested)?suggested:(saved?.address||'');
  updateLinks();$('boot').hidden=true;showSetup(!active);updateCompose();
}
start().catch(err=>{$('boot').textContent='Impossible d’ouvrir la messagerie. '+err.message;});
if('serviceWorker' in navigator)navigator.serviceWorker.register('./sw.js').catch(()=>{});
