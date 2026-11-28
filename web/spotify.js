// OAuth tokens live in this browser tab. The ESP32 only serves the interface.
const SpotifyRemote = (() => {
  const callback = 'http://127.0.0.1:43819/callback';
  const baseScope = 'user-read-playback-state user-modify-playback-state';
  const scope = [baseScope, 'user-read-currently-playing', 'user-library-read', 'user-library-modify',
    'playlist-read-private', 'playlist-read-collaborative', 'playlist-modify-private', 'playlist-modify-public',
    'user-read-recently-played', 'user-read-private', 'user-follow-read'].join(' ');
  function base64url(bytes) {
    return btoa(String.fromCharCode(...bytes)).replace(/=/g,'').replace(/\+/g,'-').replace(/\//g,'_');
  }
  function randomKey() { return base64url(crypto.getRandomValues(new Uint8Array(32))); }

  // SubtleCrypto is unavailable on plain home-network HTTP. A 43-character
  // PKCE verifier always fits in one padded SHA-256 block (FIPS 180-4).
  function localChallenge(verifier) {
    if (!/^[A-Za-z0-9_-]{43}$/.test(verifier)) throw Error('Invalid PKCE verifier.');
    const words = new Uint32Array(64), bytes = new Uint8Array(64);
    bytes.set(new TextEncoder().encode(verifier)); bytes[43]=128;
    const view=new DataView(bytes.buffer); view.setUint32(60,43*8);
    for(let i=0;i<16;i++)words[i]=view.getUint32(4*i);
    const rot=(x,n)=>(x>>>n)|(x<<(32-n));
    for(let i=16;i<64;i++) {
      const x=words[i-15],y=words[i-2];
      words[i]=words[i-16]+(rot(x,7)^rot(x,18)^(x>>>3))+words[i-7]+(rot(y,17)^rot(y,19)^(y>>>10));
    }
    const constants=[
      0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
      0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
      0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
      0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
      0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
      0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
      0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
      0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2];
    const initial=[0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19];
    let [a,b,c,d,e,f,g,h]=initial;
    for(let i=0;i<64;i++){
      const t1=h+(rot(e,6)^rot(e,11)^rot(e,25))+((e&f)^(~e&g))+constants[i]+words[i];
      const t2=(rot(a,2)^rot(a,13)^rot(a,22))+((a&b)^(a&c)^(b&c));
      h=g;g=f;f=e;e=(d+t1)|0;d=c;c=b;b=a;a=(t1+t2)|0;
    }
    [a,b,c,d,e,f,g,h].forEach((v,i)=>view.setUint32(i*4,v+initial[i]));
    return base64url(bytes.subarray(0,32));
  }
  async function challenge(verifier) {
    if (!crypto.subtle) return localChallenge(verifier);
    return base64url(new Uint8Array(await crypto.subtle.digest('SHA-256',new TextEncoder().encode(verifier))));
  }
  function returnCode(value,pending) {
    if(!pending || Date.now()-pending.at>600000) throw Error('Sign-in expired. Connect your account again.');
    let url;
    try {url=new URL(value);} catch {throw Error('Paste the full return address from the Spotify sign-in tab.');}
    if(url.origin+url.pathname!==callback || url.hash || url.username || url.password ||
       url.searchParams.get('state')!==pending.state) throw Error('This return address does not match this sign-in.');
    if(url.searchParams.get('error')) throw Error('Spotify sign-in was cancelled. You can connect again.');
    const code=url.searchParams.get('code');
    if(!code)throw Error('The return address is missing the authorization code.');
    return code;
  }
  function parseItem(input) {
    const value = String(input || '').trim();
    let match = /^spotify:(track|album|artist|playlist):([a-zA-Z0-9]{22})$/.exec(value);
    if (!match) {
      try {
        const url = new URL(value);
        if (url.origin === 'https://open.spotify.com' && !url.username && !url.password)
          match = /^\/(?:intl-[\w-]+\/)?(track|album|artist|playlist)\/([a-zA-Z0-9]{22})\/?$/.exec(url.pathname);
      } catch { /* A search query can be ordinary text. */ }
    }
    return match ? {type:match[1], id:match[2], uri:'spotify:'+match[1]+':'+match[2]} : null;
  }
  function playBody(input) {
    if (!input.trim()) return undefined;
    const item = parseItem(input);
    if (!item) throw Error('Use a Spotify song, artist, album or playlist link.');
    return item.type === 'track' ? {uris:[item.uri]} : {context_uri:item.uri};
  }
  return {callback, baseScope, scope, randomKey, challenge, localChallenge, returnCode, parseItem, playBody};
})();

// Changing device sessions or signing out invalidates outstanding requests. A shared
// refresh prevents parallel catalog/player requests from rotating the same token twice.
const Spotify = (() => {
  const base = 'https://api.spotify.com/v1/';
  const key = 'matrix.spotify.';
  let epoch = 0, refreshFlight = null, retryAt = 0, popup = null;
  function stored(name) {
    try { return JSON.parse(sessionStorage.getItem(key+name) || 'null'); }
    catch { return null; }
  }
  function write(name, value) {
    if (value) sessionStorage.setItem(key+name, JSON.stringify(value));
    else sessionStorage.removeItem(key+name);
  }
  function abortOld(generation) {
    if (generation !== epoch) throw new DOMException('The signed-in account changed.', 'AbortError');
  }
  function logout() {
    ++epoch; refreshFlight=null; retryAt=0;
    write('account',null); write('pending',null); write('device',null);
    if (popup && !popup.closed) popup.close();
    popup=null;
  }
  function account() { return stored('account'); }
  function pending() {
    const value=stored('pending');
    return value && Date.now()-value.at <= 600000 ? value : null;
  }
  function has(scopes) {
    const current=account();
    if (!current) return false;
    const granted=new Set((current.scope ?? SpotifyRemote.baseScope).split(' '));
    return scopes.every(scope=>granted.has(scope));
  }
  function error(message,status) { return Object.assign(new Error(message), {status}); }
  async function fetchTimed(url,options,read) {
    const abort=new AbortController(), timeout=setTimeout(()=>abort.abort(),15000);
    try {
      const response=await fetch(url,{...options, credentials:'omit',redirect:'error',cache:'no-store',referrerPolicy:'no-referrer',signal:abort.signal});
      return {response,data:await read(response)};
    }
    catch (e) { throw Error(abort.signal.aborted ? 'Spotify timed out. Try again.' : 'Could not reach Spotify. Check this device’s internet connection.'); }
    finally { clearTimeout(timeout); }
  }
  async function token(fields, prior, requestedScope, generation) {
    const {response,data}=await fetchTimed('https://accounts.spotify.com/api/token',
      {method:'POST',body:new URLSearchParams(fields)},r=>r.json());
    abortOld(generation);
    if (!response.ok) {
      if (fields.grant_type==='refresh_token' && data.error==='invalid_grant') {
        logout(); throw error('Your Spotify authorization expired. Connect again.',401);
      }
      throw error('Spotify could not authorize this app. Check its Client ID and redirect URI.',response.status);
    }
    const refresh=data.refresh_token || prior?.refresh;
    if (!data.access_token || !refresh) throw Error('Spotify returned an incomplete authorization.');
    return {client:fields.client_id, access:data.access_token, refresh,
      scope:data.scope ?? prior?.scope ?? requestedScope, expires:Date.now()+Number(data.expires_in || 3600)*1000};
  }
  function renewed(prior,generation) {
    if (refreshFlight) return refreshFlight;
    const flight=token({grant_type:'refresh_token',refresh_token:prior.refresh,client_id:prior.client},
      prior,SpotifyRemote.baseScope,generation).then(fresh=>{abortOld(generation);write('account',fresh);return fresh;});
    refreshFlight=flight;
    const release=()=>{if(refreshFlight===flight) refreshFlight=null;};
    flight.then(release,release);
    return flight;
  }
  async function begin(input) {
    const client=input.trim();
    if(!/^[a-fA-F0-9]{32}$/.test(client)) throw Error('Enter the 32-character public Client ID from your Spotify app.');
    const win=window.open('about:blank','_blank');
    if(!win) throw Error('Allow a pop-up for this panel, then connect again.');
    try {
      const verifier=SpotifyRemote.randomKey(), state=SpotifyRemote.randomKey();
      const params=new URLSearchParams({client_id:client,response_type:'code',redirect_uri:SpotifyRemote.callback,
        scope:SpotifyRemote.scope,state,code_challenge_method:'S256',code_challenge:await SpotifyRemote.challenge(verifier)});
      write('pending',{client,verifier,state,scope:SpotifyRemote.scope,at:Date.now()});
      localStorage.setItem(key+'client',client); popup=win;
      win.location.replace('https://accounts.spotify.com/authorize?'+params);
    } catch (e) { win.close(); throw e; }
  }
  async function finish(url) {
    const auth=pending(), code=SpotifyRemote.returnCode(url,auth), generation=epoch;
    write('pending',null);
    const fresh=await token({grant_type:'authorization_code',code,redirect_uri:SpotifyRemote.callback,
      client_id:auth.client,code_verifier:auth.verifier},null,auth.scope || SpotifyRemote.baseScope,generation);
    abortOld(generation); ++epoch; refreshFlight=null; retryAt=0;
    write('account',fresh); write('device',null);
    if(popup && !popup.closed)popup.close();
    popup=null;
  }
  function callbackMessage(event,receive) {
    if (!popup || event.source!==popup || event.origin!==new URL(SpotifyRemote.callback).origin) return;
    if (event.data?.type==='matrix-spotify-ready' && pending())
      popup.postMessage({type:'matrix-spotify-request',state:pending().state},event.origin);
    if (event.data?.type==='matrix-spotify-callback' && typeof event.data.url==='string') receive(event.data.url);
  }
  function apiUrl(path) {
    const u=new URL(path,base);
    if (u.origin!==new URL(base).origin || !u.pathname.startsWith('/v1/') || u.username || u.password || u.hash)
      throw Error('Invalid Spotify API address.');
    return u;
  }
  function nextPage(current,next) {
    if (!next) return null;
    try {
      const u=apiUrl(next);
      return u.pathname===apiUrl(current).pathname ? u.pathname.slice(4)+u.search : null;
    } catch { return null; }
  }
  async function api(method,path,body) {
    const url=apiUrl(path), generation=epoch;
    if(Date.now()<retryAt)throw error('Spotify is rate limiting requests. Try again in '+Math.ceil((retryAt-Date.now())/1000)+' seconds.',429);
    let cred=account();
    if(!cred)throw error('Connect your Spotify account first.',401);
    if(Date.now()>=cred.expires-30000) cred=await renewed(cred,generation);
    for(let attempt=0;attempt<2;attempt++) {
      abortOld(generation);
      const {response,data}=await fetchTimed(url.href,{method, headers:{Authorization:'Bearer '+cred.access,...(body?{'Content-Type':'application/json'}:{})},
        body:body?JSON.stringify(body):undefined},r=>r.ok && r.status!==204?r.text():null);
      abortOld(generation);
      if(response.status===204)return null;
      if(response.ok) {
        return data ? JSON.parse(data) : null;
      }
      if(response.status===401 && !attempt) {
        const latest=account();
        cred=latest && latest.access!==cred.access ? latest : await renewed(cred,generation);
        continue;
      }
      if(response.status===429) {
        const seconds=Math.max(1,Number(response.headers.get('Retry-After')) || 30);
        retryAt=Date.now()+seconds*1000;throw error('Spotify requested a pause. Try again in '+seconds+' seconds.',429);
      }
      if(response.status===401) {logout();throw error('Spotify sign-in expired. Connect again.',401);}
      if(response.status===403)throw error('Spotify denied this action. Check app access, permissions and player restrictions.',403);
      if(response.status===404)throw error(path.startsWith('me/player')?'Player unavailable. Open Spotify on the wired player and refresh devices.':'Spotify could not find this item.',404);
      throw error('Spotify request failed (HTTP '+response.status+').',response.status);
    }
  }
  return {account,pending,has,logout,begin,finish,callbackMessage,api,nextPage,
    selected:()=>stored('device') || '',setSelected:id=>write('device',id || null),
    client:()=>localStorage.getItem(key+'client') || account()?.client || '', get generation(){return epoch;},
    get retryAt(){return retryAt;}};
})();
