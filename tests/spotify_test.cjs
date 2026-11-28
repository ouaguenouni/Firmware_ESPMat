const fs=require('node:fs'), vm=require('node:vm'), assert=require('node:assert/strict');
const {createHash,webcrypto}=require('node:crypto');
const store=()=>{
  const items=new Map();
  return {getItem:k=>items.get(k)??null,setItem:(k,v)=>items.set(k,v),removeItem:k=>items.delete(k)};
};
const calls=[], replies=[];
let authAddress,now=Date.now();
const popup={location:{replace(v){authAddress=v;}},close(){this.closed=true;},postMessage(){},closed:false};
const session=store(),local=store();
const env={URL,URLSearchParams,TextEncoder,Uint8Array,Uint32Array,DataView,btoa,AbortController,DOMException,
  setTimeout,clearTimeout,Date:class extends Date{static now(){return now;}},crypto:webcrypto,
  sessionStorage:session,localStorage:local,window:{open(){popup.closed=false;return popup;}},
  fetch:async(url,init)=>{calls.push([url,init]);assert.ok(replies.length,'unexpected request for '+url);return replies.shift();}};
vm.createContext(env);vm.runInContext(fs.readFileSync('web/spotify.js','utf8'),env);
const protocol=vm.runInContext('SpotifyRemote',env),api=vm.runInContext('Spotify',env);
const obj=x=>JSON.parse(JSON.stringify(x));
const response=(data,status=200)=>({ok:status>=200&&status<300,status,headers:{get:()=> '4'},
  json:async()=>data,text:async()=>data===undefined?'':JSON.stringify(data)});
const client='ab'.repeat(16),id='0123456789ABCDEabcde01';
const sessionKey='matrix.spotify.account';
function grant(fields={}){session.setItem(sessionKey,JSON.stringify({client,access:'a',refresh:'r',expires:now+60000,...fields}));}
(async()=>{
  const verifier='dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk';
  assert.equal(protocol.localChallenge(verifier),'E9Melhoa2OwvFrEMTJguCHaoeK1t8URWbuGJSstw-cM');
  for(let i=0;i<30;i++){const v=protocol.randomKey();assert.equal(protocol.localChallenge(v),createHash('sha256').update(v).digest('base64url'));}
  assert.deepEqual(obj(protocol.playBody('https://open.spotify.com/intl-fr/track/'+id+'?si=x')),{uris:['spotify:track:'+id]});
  for(const type of ['album','artist','playlist'])assert.deepEqual(obj(protocol.playBody('spotify:'+type+':'+id)),{context_uri:'spotify:'+type+':'+id});
  assert.equal(protocol.playBody(''),undefined);
  for(const v of ['https://example.org/track/'+id,'https://bad@open.spotify.com/track/'+id,'spotify:track:fake'])
    assert.throws(()=>protocol.playBody(v));
  assert.equal(api.nextPage('search?q=x','https://api.spotify.com/v1/search?q=x&offset=10'),'search?q=x&offset=10');
  for(const next of ['https://x.test/v1/search','https://api.spotify.com/v1/me','https://api.spotify.com/other','https://user@api.spotify.com/v1/search'])
    assert.equal(api.nextPage('search',next),null);
  await assert.rejects(api.api('GET','https://another.test/v1/search'),/Invalid/);
  await assert.rejects(api.begin('wrong'),/32-character/);assert.equal(calls.length,0);
  await api.begin(client);
  const auth=new URL(authAddress),pending=api.pending(),url=protocol.callback+'?code=test-code&state='+pending.state;
  assert.equal(auth.origin,'https://accounts.spotify.com');assert.equal(auth.searchParams.get('redirect_uri'),protocol.callback);
  assert.equal(auth.searchParams.get('code_challenge'),await protocol.challenge(pending.verifier));
  for(const scope of ['user-read-playback-state','user-library-modify','playlist-modify-private','user-read-recently-played'])
    assert(auth.searchParams.get('scope').split(' ').includes(scope));
  for(const bad of [url.replace('127.0.0.1','localhost'),url+'x',url.replace('/callback','/other')])
    assert.throws(()=>protocol.returnCode(bad,pending));
  assert.throws(()=>protocol.returnCode(url,{...pending,at:0}));assert.throws(()=>protocol.returnCode(url.replace('code=test-code','error=access_denied'),pending));
  let received=0;const event={source:popup,origin:new URL(url).origin,data:{type:'matrix-spotify-callback',url}};
  api.callbackMessage({...event,origin:'https://example.net'},()=>received++);
  api.callbackMessage({...event,source:{}},()=>received++);assert.equal(received,0);
  api.callbackMessage(event,value=>{assert.equal(value,url);received++;});assert.equal(received,1);
  replies.push(response({access_token:'first',refresh_token:'refresh1',expires_in:3600}));
  await api.finish(url);assert.equal(api.pending(),null);assert(api.has(['user-library-modify']));
  assert.equal(calls[0][1].body.get('code_verifier'),pending.verifier);assert.equal(local.getItem(sessionKey),null);
  const body={uris:['spotify:track:'+id]};
  replies.push(response(null,401),response({access_token:'second',refresh_token:'rotated',expires_in:3600}),response(null,204));
  assert.equal(await api.api('PUT','me/player/play?device_id=phone',body),null);
  assert.deepEqual(JSON.parse(calls.at(-1)[1].body),body);assert.equal(calls.at(-1)[1].headers.Authorization,'Bearer second');
  assert.equal(api.account().refresh,'rotated');assert.equal(api.has(['user-library-modify']),true);
  replies.push(response(undefined));assert.equal(await api.api('PUT','me/library'),null);
  for(const code of [403,404]){replies.push(response({},code));await assert.rejects(api.api('GET','me/player'),e=>e.status===code);}
  replies.push(response({},429));await assert.rejects(api.api('GET','me/player'),e=>e.status===429);
  const count=calls.length;await assert.rejects(api.api('GET','me/player'),/rate limiting/);assert.equal(calls.length,count);now+=5000;
  // An older sign-in can control playback immediately. Unconsented scopes require a new sign-in.
  grant({expires:0});assert(api.has(['user-modify-playback-state']));assert.equal(api.has(['user-library-read']),false);
  replies.push(response({access_token:'new',expires_in:3600}),response({x:1}),response({x:2}));
  const results=await Promise.all([api.api('GET','me/player'),api.api('GET','me/player/devices')]);
  assert.deepEqual(obj(results),[{x:1},{x:2}]);assert.equal(calls.length-count,3);assert.equal(api.account().refresh,'r');
  grant({expires:0});replies.push(response({error:'invalid_grant'},400));
  await assert.rejects(api.api('GET','me/player'),/expired/);assert.equal(api.account(),null);
  grant();let release;replies.push(new Promise(resolve=>{release=resolve;}));
  const old=api.api('GET','me/player');api.setSelected('phone');api.logout();release(response({test:true}));
  await assert.rejects(old,e=>e.name==='AbortError');assert.equal(api.selected(),'');
  grant();assert.equal(api.client(),client);
  replies.push(response(null,401),response({access_token:'invalid',expires_in:500}),response(null,401));
  await assert.rejects(api.api('GET','me/player'),/expired/);assert.equal(api.account(),null);
  assert(calls.every(([u,init])=>['api.spotify.com','accounts.spotify.com'].includes(new URL(u).host) && init.redirect==='error' && init.credentials==='omit'));
  console.log('Spotify authorization, legacy scopes, request isolation, token rotation, concurrent refresh and rate limits passed.');
})().catch(e=>{console.error(e);process.exitCode=1;});
