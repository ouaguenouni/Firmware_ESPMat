const prefix='espmat-phone-shell-', cacheName=prefix+'2';
const files=['./','./phone.css?v=2','./phone.mjs?v=2','./message-crypto.mjs?v=2','./manifest.webmanifest?v=2','./icon-192.png','./icon-512.png'];
const root=new URL('./',self.registration.scope);
const resources=new Set(files.map(file=>new URL(file,root).href));
self.addEventListener('install',event=>{
  event.waitUntil(caches.open(cacheName).then(cache=>cache.addAll(files.map(file=>new Request(file,{cache:'reload'})))).then(()=>self.skipWaiting()));
});
self.addEventListener('activate',event=>{
  event.waitUntil(caches.keys().then(names=>Promise.all(names.filter(n=>n.startsWith(prefix)&&n!==cacheName).map(n=>caches.delete(n)))).then(()=>self.clients.claim()));
});
self.addEventListener('fetch',event=>{
  if(event.request.method!=='GET')return;
  const url=new URL(event.request.url);
  if(event.request.mode==='navigate' && url.origin===root.origin && [root.pathname,root.pathname+'index.html'].includes(url.pathname)){
    event.respondWith(fetch(event.request).catch(()=>caches.match(root.href)));
  }else if(resources.has(url.href)){
    event.respondWith(caches.open(cacheName).then(async cache=>(await cache.match(event.request))||fetch(event.request)));
  }
});
