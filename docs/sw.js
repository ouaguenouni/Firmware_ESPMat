import {current,handlePush,subscribeReply} from './courrier.mjs?v=3';
const prefix='espmat-phone-shell-',cacheName=prefix+'3';
const files=['./','./phone.css?v=3','./phone.mjs?v=3','./phone-inbox.mjs?v=3','./courrier.mjs?v=3','./message-crypto.mjs?v=3','./manifest.webmanifest?v=3','./icon-192.png','./icon-512.png'];
const root=new URL('./',self.registration.scope),resources=new Set(files.map(f=>new URL(f,root).href));
self.addEventListener('install',e=>e.waitUntil(caches.open(cacheName).then(c=>c.addAll(files.map(f=>new Request(f,{cache:'reload'})))).then(()=>self.skipWaiting())));
self.addEventListener('activate',e=>e.waitUntil(caches.keys().then(names=>Promise.all(names.filter(n=>n.startsWith(prefix)&&n!==cacheName).map(n=>caches.delete(n)))).then(()=>self.clients.claim())));
self.addEventListener('fetch',e=>{
  if(e.request.method!=='GET')return;const url=new URL(e.request.url);
  if(e.request.mode==='navigate' && url.origin===root.origin && [root.pathname,root.pathname+'index.html'].includes(url.pathname)){
    e.respondWith(fetch(e.request).catch(()=>caches.match(root.href)));
  }else if(resources.has(url.href)){e.respondWith(caches.open(cacheName).then(async c=>(await c.match(e.request))||fetch(e.request)));}
});
self.addEventListener('push',e=>{
  let payload;try{payload=e.data?.json();}catch{return;}
  e.waitUntil(handlePush(self.registration,payload).then(async()=>{
    for(const tab of await self.clients.matchAll({type:'window'}))tab.postMessage('courrier');
  }));
});
self.addEventListener('pushsubscriptionchange',e=>e.waitUntil(current().then(state=>state?.enabled?subscribeReply(state.box,self.registration):undefined)));
self.addEventListener('notificationclick',e=>{
  e.notification.close();const id=Number(e.notification.data?.id)||0;
  e.waitUntil((async()=>{
    for(const tab of await self.clients.matchAll({type:'window',includeUncontrolled:true})){
      const u=new URL(tab.url);if(u.origin===root.origin && [root.pathname,root.pathname+'index.html'].includes(u.pathname)){
        await tab.focus();tab.postMessage({open:id});return;
      }
    }
    return self.clients.openWindow(new URL('#courrier-'+id,root).href);
  })());
});
