import { generatePhoneKey, publicLine, mailbox, encryptMessage, pairingTag } from './message-crypto.mjs?v=2';

const $=id=>document.getElementById(id);
const pendingKey='acacias.invitation.v2', peerKey='pairedV2';
let db, phone, active, installPrompt;

function openStore(){
  return new Promise((resolve,reject)=>{
    const r=indexedDB.open('espmat-phone-messages',1);
    r.onupgradeneeded=()=>r.result.createObjectStore('settings');
    r.onerror=()=>reject(r.error);r.onsuccess=()=>resolve(r.result);
  });
}
function setting(key,value,onlyIfMissing=false){
  return new Promise((resolve,reject)=>{
    const tx=db.transaction('settings',value===undefined?'readonly':'readwrite');
    const store=tx.objectStore('settings'),query=store.get(key);
    let result;
    query.onsuccess=()=>{
      result=query.result;
      if(value===null){store.delete(key);result=undefined;}
      else if(value!==undefined && (!onlyIfMissing || result===undefined)){store.put(value,key);result=value;}
    };
    tx.oncomplete=()=>resolve(result);
    tx.onabort=()=>reject(tx.error||Error('Stockage du navigateur indisponible.'));
  });
}
function privateOrigin(input){
  try{
    const u=new URL(input);
    if(u.protocol!=='http:' || u.username || u.password || u.origin!==input || u.port)return '';
    const host=u.hostname;
    if(host.endsWith('.local') || /^(10\.|192\.168\.|172\.(1[6-9]|2\d|3[01])\.)/.test(host) && /^\d+\.\d+\.\d+\.\d+$/.test(host))return u.origin;
  }catch{}
  return '';
}
function panel(html){
  $('page').classList.toggle('inside',Boolean(html));
  $('panel').innerHTML=html;
}
function showError(message){
  panel('<h2>Association interrompue</h2><p id="reason" role="alert"></p><p>Sur le Wi-Fi de la matrice, rouvre ses réglages et touche « Associer cet appareil ».</p>');
  $('reason').textContent=message;
}
function remember(value){sessionStorage.setItem(pendingKey,JSON.stringify(value));}
function pending(){
  try{
    const p=JSON.parse(sessionStorage.getItem(pendingKey));
    if(p && Date.now()-p.since>=0 && Date.now()-p.since<180000 && privateOrigin(p.radio))return p;
  }catch{}
  return null;
}
function goLocal(p,step,fields){
  const u=new URL('/radio',p.radio);
  u.hash=step+'?'+new URLSearchParams({token:p.token,...fields});location.replace(u.href);
}
async function identity(){
  if(!phone)phone=await setting('identity');
  if(!phone)phone=await setting('identity',await generatePhoneKey(),true);
  return phone;
}
function offer(p){
  panel('<h2>Associer cet appareil</h2><p>Garde cet onglet ouvert sur le même Wi-Fi. Tu vas comparer un repère avec celui de la matrice.</p><button id="continue">Continuer</button>');
  $('continue').onclick=async e=>{
    e.currentTarget.disabled=true;
    try{remember(p);goLocal(p,'app-key',{public:await publicLine(await identity())});}
    catch(err){showError(err.message);}
  };
}
async function compare(p,again){
  const box=await mailbox(await identity(),p.peer);
  panel('<h2>Vérifie le repère</h2><p>La matrice et cet appareil doivent afficher le même repère.</p><output id="repere"></output><form id="verify"><label for="pin">Six chiffres affichés sur la matrice</label><input id="pin" inputmode="numeric" pattern="[0-9]{6}" maxlength="6" autocomplete="off" required><button id="confirm">Valider l’association</button></form><p class="feedback" id="hint" role="status"></p>');
  $('repere').textContent=box.check;
  if(again)$('hint').textContent='Code incorrect. Relis les six chiffres sur la matrice.';
  $('verify').onsubmit=async e=>{
    e.preventDefault();
    const pin=$('pin').value;
    if(!/^\d{6}$/.test(pin))return;
    $('confirm').disabled=true;
    try{goLocal(p,'app-proof',{proof:await pairingTag(box.mac,p.token,pin)});}
    catch(err){showError(err.message);}
  };
}
function compose(box){
  active=box;
  panel('<h2>Écrire au cadran</h2><form id="send-form"><label for="message">Ton message</label><textarea id="message" rows="3" maxlength="120" required aria-describedby="size"></textarea><div class="meta" id="size"></div><label for="seconds">Durée d’affichage</label><div class="duration"><input type="number" id="seconds" min="5" max="120" value="20" required><span>secondes</span></div><button id="send">Envoyer</button></form><p id="delivery" class="feedback" role="status"></p><button class="secondary" type="button" id="install" hidden>Ajouter à l’écran d’accueil</button><details><summary>Cet appareil</summary><button class="secondary" id="forget">Oublier l’association dans ce navigateur</button></details>');
  let busy=false;
  const message=()=>$('message').value.replace(/[\r\n\t]+/g,' ').trim();
  function count(){
    const n=new TextEncoder().encode(message()).length;
    $('size').textContent=n+' / 120 octets';$('send').disabled=busy || !n || n>120;
  }
  $('message').oninput=count;count();
  $('send-form').onsubmit=async e=>{
    e.preventDefault();if(busy || !active)return;
    busy=true;count();$('delivery').textContent='Envoi en cours…';
    const text=message(),seconds=Number($('seconds').value);
    try{
      const body=await encryptMessage(box.aes,text,seconds);
      const r=await fetch('https://ntfy.sh/'+box.topic+'?firebase=no',{method:'POST',body,credentials:'omit',redirect:'error',referrerPolicy:'no-referrer',signal:AbortSignal.timeout(15000)});
      if(!r.ok)throw Error('Le relais a refusé le message (HTTP '+r.status+').');
      if(message()===text)$('message').value='';
      $('delivery').textContent='Message accepté par le relais pour un affichage de '+seconds+' secondes.';
    }catch(err){$('delivery').textContent=err instanceof TypeError || err.name==='TimeoutError'?'Le relais n’a pas confirmé l’envoi. Vérifie ta connexion.':err.message;}
    finally{busy=false;count();}
  };
  $('forget').onclick=async()=>{
    if(busy)return;
    try{await setting(peerKey,null);sessionStorage.removeItem(pendingKey);active=null;panel('');}
    catch(err){$('delivery').textContent=err.message;}
  };
  $('install').hidden=!installPrompt;
  $('install').onclick=async()=>{if(installPrompt){await installPrompt.prompt();installPrompt=null;$('install').hidden=true;}};
}
window.addEventListener('beforeinstallprompt',e=>{
  e.preventDefault();installPrompt=e;if($('install'))$('install').hidden=false;
});
async function start(){
  const [step,raw]=location.hash.slice(1).split('?'),data=new URLSearchParams(raw),token=data.get('token');
  if(location.hash)history.replaceState(null,'',location.pathname);
  const validToken=/^[0-9a-f]{32}$/.test(token||'');
  const radio=privateOrigin(data.get('radio'));
  const incoming=step==='invitation' && validToken && radio;
  let p=pending();
  try{
    db=await openStore();
    if(incoming){offer({radio,token,since:Date.now()});return;}
    if(validToken && p && p.token===token){
      if(step==='repere'){
        p.peer=data.get('peer')||'';await mailbox(await identity(),p.peer);remember(p);
        await compare(p,false);return;
      }
      if(p.peer && step==='ressaisir'){await compare(p,true);return;}
      if(p.peer && step==='valide'){
        const box=await mailbox(await identity(),p.peer);
        if(await pairingTag(box.mac,p.token)!==data.get('receipt'))throw Error('Confirmation de la matrice invalide.');
        await setting(peerKey,{peer:p.peer});sessionStorage.removeItem(pendingKey);
        compose(box);$('delivery').textContent='Appareil associé. Tu peux quitter le Wi-Fi.';
        navigator.storage?.persist?.().catch(()=>{});return;
      }
    }
    if(!step && p?.peer){await compare(p,false);return;}
    const saved=await setting(peerKey);
    if(saved && (phone=await setting('identity')))compose(await mailbox(phone,saved.peer));
  }catch(err){if(incoming || p || active)showError(err.message);}
}
start();
if('serviceWorker' in navigator)navigator.serviceWorker.register('./sw.js').catch(()=>{});
