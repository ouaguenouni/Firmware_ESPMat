import {encryptLetter} from './message-crypto.mjs?v=3';
import {addLetter,bindBox,current,disableReply,forgetBox,historyFor,poll,setSending,statusLabel,subscribeReply,supportsPush} from './courrier.mjs?v=3';

export async function mountMailbox(box,{panel,forget,install,canInstall,openLetter}){
  const $=id=>document.getElementById(id),bytes=t=>new TextEncoder().encode(t).length;
  await bindBox(box);
  panel('<h2>Écrire au cadran</h2><form id="send-form"><label for="message">Sujet sur la boîte</label><input id="message" maxlength="120" required autocomplete="off"><label for="letter-body">Texte à ouvrir sur la télécommande <small>(facultatif)</small></label><textarea id="letter-body" rows="4" maxlength="896"></textarea><div class="meta" id="size"></div><label for="seconds">Retirer après</label><select id="seconds"><option value="300">5 minutes</option><option value="900">15 minutes</option><option value="1800">30 minutes</option><option value="3600" selected>1 heure</option></select><button id="send">Envoyer</button></form><p id="delivery" class="feedback" role="status"></p><section id="tracking" hidden><h2>Suivi du courrier</h2><div id="history" aria-live="polite"></div><p id="offline" class="note"></p></section><section><h3>Notifications de réponse</h3><p id="push-state" class="note"></p><button class="secondary" id="push" type="button"></button></section><button class="secondary" type="button" id="install" hidden>Ajouter à l’écran d’accueil</button><details><summary>Cet appareil</summary><p class="note">Le suivi du courrier nécessite la version 1.5.0 ou ultérieure sur la boîte.</p><button class="secondary" id="forget">Oublier l’association dans ce navigateur</button></details>');
  let busy=false,syncing=false,live=true,watch,expiry,lastSync=0,enabled=false,historySignature='';
  const message=()=>$('message').value.trim();
  const body=()=>$('letter-body').value.replace(/\r\n?/g,'\n').trim();
  function count(){
    const titleBytes=bytes(message()),bodyBytes=bytes(body());
    $('size').textContent=titleBytes+' / 120 octets · '+bodyBytes+' / 896 octets';
    $('send').disabled=busy||!titleBytes||titleBytes>120||bodyBytes>896;
  }
  function line(tag,value){const e=document.createElement(tag);e.textContent=value;return e;}
  async function render(){
    const rows=await historyFor(box.topic);if(!live)return;
    const now=Date.now(),signature=JSON.stringify(rows.map(m=>[m.id,m.subject,statusLabel(m,now),m.reply]));
    if(signature!==historySignature){
      historySignature=signature;$('tracking').hidden=!rows.length;$('history').replaceChildren();
      for(const m of rows.slice().reverse()){
        const card=document.createElement('article'),label=statusLabel(m,now);card.id='courrier-'+m.id;card.tabIndex=-1;
        const date=new Date(m.id).toLocaleString('fr-FR',{day:'numeric',month:'short',hour:'2-digit',minute:'2-digit'});
        card.append(line('h3',m.subject||'Courrier du '+date),line('p',label));
        if(m.subject)card.append(line('small',date));
        if(m.reply)card.append(line('blockquote',m.reply));
        $('history').append(card);
      }
    }
    clearTimeout(expiry);
    const next=Math.min(...rows.filter(m=>m.until>now).map(m=>m.until));
    if(Number.isFinite(next))expiry=setTimeout(()=>render().catch(feedback),Math.max(1,next-now));
  }
  function focusLetter(id){const target=$('courrier-'+id)||$('tracking');if(target&&!target.hidden){target.scrollIntoView?.({block:'center'});target.focus?.({preventScroll:true});}}
  function feedback(err){if(live)$('delivery').textContent=err.message;}
  async function sync(){
    clearTimeout(watch);if(!live||document.hidden||syncing)return;
    syncing=true;
    try{
      const sent=(await historyFor(box.topic)).length;
      if(sent){
        const start=Date.now();await poll(box,lastSync?(start-lastSync)/1000+15:43200);
        lastSync=start;if(live)$('offline').textContent='';
      }
    }catch{if(live)$('offline').textContent='Suivi hors ligne. Les confirmations seront vérifiées à la reconnexion.';}
    finally{
      syncing=false;
      if(live){await render().catch(feedback);if(!document.hidden)watch=setTimeout(sync,7500);}
    }
  }
  $('message').oninput=$('letter-body').oninput=count;count();
  $('send-form').onsubmit=async e=>{
    e.preventDefault();if(busy||!live)return;const subject=message(),contents=body(),seconds=Number($('seconds').value);
    if(!subject || bytes(subject)>120 || bytes(contents)>896 || !Number.isInteger(seconds)||seconds<5||seconds>3600){feedback(Error('Vérifie le sujet, le texte et la durée.'));return;}
    busy=true;count();$('delivery').textContent='Envoi en cours…';let item;
    try{
      item=await addLetter(box.topic,subject,seconds);
      const wire=await encryptLetter(box.aes,subject,contents,seconds,item.id);
      const r=await fetch('https://ntfy.sh/'+box.topic+'?firebase=no',{method:'POST',body:wire,credentials:'omit',redirect:'error',referrerPolicy:'no-referrer',signal:AbortSignal.timeout(15000)});
      if(!r.ok){await setSending(box.topic,item.id,true);throw Error('Le relais a refusé le message.');}
      if(message()===subject && body()===contents){$('message').value='';$('letter-body').value='';}
      $('delivery').textContent='Envoyé. En attente de la boîte.';
    }catch(err){feedback(err instanceof TypeError || err.name==='TimeoutError'?Error('Envoi non confirmé. Le suivi reste actif.'):err);}
    finally{busy=false;count();await render().catch(feedback);void sync();}
  };
  function pushControls(){
    const available=supportsPush(),blocked=available && Notification.permission==='denied';
    $('push').hidden=!available || (blocked&&!enabled);
    $('push').textContent=enabled?'Désactiver les notifications':'Activer les notifications';
    $('push-state').textContent=!available?'Les réponses restent consultables ici. Pour les notifications sur Android, ouvre Acacias dans Chrome.':
      blocked?'Les notifications sont bloquées dans les réglages du site.':
      enabled?'Ton téléphone te prévient quand quelqu’un te répond.':'Une alerte discrète peut te prévenir, même quand Acacias est fermée.';
  }
  const stored=await current();enabled=stored.enabled;pushControls();
  $('push').onclick=async()=>{
    if($('push').disabled)return;$('push').disabled=true;
    try{
      if(enabled){await disableReply(box);enabled=false;}
      else{
        const permission=await Notification.requestPermission();
        if(permission!=='granted'){pushControls();return;}
        const reg=await navigator.serviceWorker.getRegistration();if(!reg)throw Error('Recharge Acacias pour activer les notifications.');
        await subscribeReply(box,await navigator.serviceWorker.ready);enabled=true;
      }
      pushControls();
    }catch(err){feedback(err);}finally{$('push').disabled=false;}
  };
  if(enabled && supportsPush() && Notification.permission==='granted' && (!stored.renewed||Date.now()-stored.renewed>86400000))
    navigator.serviceWorker.ready.then(reg=>subscribeReply(box,reg)).catch(feedback);
  const resumed=()=>{if(live && !document.hidden){void render().catch(feedback);void sync();}};
  document.addEventListener('visibilitychange',resumed);window.addEventListener('online',resumed);
  const pushed=async e=>{if(!live)return;await render().catch(feedback);if(e.data?.open)focusLetter(e.data.open);else resumed();};
  navigator.serviceWorker?.addEventListener('message',pushed);
  $('forget').onclick=async()=>{
    if(busy)return;
    try{
      live=false;clearTimeout(expiry);clearTimeout(watch);
      if(enabled)await disableReply(box);
      await forgetBox(box.topic);await forget();panel('');
      document.removeEventListener('visibilitychange',resumed);window.removeEventListener('online',resumed);
      navigator.serviceWorker?.removeEventListener('message',pushed);
    }catch(err){live=true;feedback(err);}
  };
  $('install').hidden=!canInstall();$('install').onclick=async()=>{await install();$('install').hidden=true;};
  await render();if(openLetter)focusLetter(openLetter);void sync();
}
