// Exercise the scripts and controls shipped in the firmware without Spotify credentials or hardware writes.
const assert=require('node:assert/strict'),fs=require('node:fs'),vm=require('node:vm');
const {webcrypto}=require('node:crypto');
const firmware=fs.readFileSync('include/web_ui.h','utf8'),source=fs.readFileSync('src/main.cpp','utf8');
const html=firmware.split('R"MUSIC_UI(')[1].split(')MUSIC_UI"')[0];
const {gunzipSync}=require('node:zlib');
for(const [name,delimiter] of [['MUSIC_UI','MUSIC_UI'],['WEB_UI','MATRIX_UI']]){
  const page=firmware.split('R"'+delimiter+'(')[1].split(')'+delimiter+'"')[0];
  const literal=firmware.split('const char '+name+'_GZIP[] PROGMEM =')[1].split(';')[0];
  const bytes=Buffer.from([...literal.matchAll(/\\x([a-f0-9]{2})/g)].map(m=>parseInt(m[1],16)));
  assert.equal(gunzipSync(bytes).toString('utf8'),page);
}
assert.match(source,/sendPage\(wifiSetupVisible\(\) \? WEB_UI : MUSIC_UI\)/);
for(const route of ['panel','setup','inge'])assert(source.includes('server.on("/'+route+'", HTTP_GET, panelTools)'));
assert.match(html,/<a .*?href="\/panel"/);assert.doesNotMatch(html,/<script src=|href="music.css"|src="spotify-mark.svg"/);
const scripts=[...html.matchAll(/<script>([\s\S]*?)<\/script>/g)].map(match=>match[1]);
assert.equal(scripts.length,1);
assert.equal(scripts[0],fs.readFileSync('web/music-bundle.min.js','utf8'));
const sources=['panel-request','spotify','phone-music','speaker','music'].map(name=>fs.readFileSync('web/'+name+'.js','utf8'));
const stamp=require('node:crypto').createHash('sha256').update("'use strict';\n"+sources.join('\n;\n')).digest('hex');
assert(scripts[0].startsWith('// Music script source SHA-256 '+stamp+'\n'));

let active=null;
class Element {
  constructor(tag){
    this.tagName=tag.toUpperCase();this.children=[];this.attrs={};this.dataset={};this.handlers={};this.text='';this._value='';
    this.hidden=false;this.open=false;this.disabled=false;this.classList={toggle(){},remove(){}};
  }
  set textContent(v){this.text=String(v);this.children=[];}
  get textContent(){return this.text+this.children.map(c=>c.textContent).join('');}
  set value(v){this._value=String(v);}
  get value(){return this._value;}
  get options(){return this.children.filter(c=>c.tagName==='OPTION');}
  set selectedIndex(i){this.value=this.options[i]?.value || '';}
  setAttribute(k,v){this.attrs[k]=String(v);}
  addEventListener(k,fn){this.handlers[k]=fn;}
  append(...nodes){
    for(const child of nodes){
      if(child.tagName==='FRAGMENT'){this.append(...child.children);continue;}
      this.children.push(child);if(this.tagName==='SELECT' && this.options.length===1)this.value=child.value;
    }
  }
  add(node){this.append(node);}
  replaceChildren(...nodes){this.children=[];this.text='';if(this.tagName==='SELECT')this.value='';this.append(...nodes);}
  focus(){active=this;}
  scrollIntoView(){}
  select(){this.selected=true;}
  showModal(){this.open=true;}
  close(){this.open=false;}
  querySelector(tag){return this.children.find(c=>c.tagName===tag.toUpperCase());}
  getContext(){return {fillRect(){}};}
  async click(){
    assert(!this.disabled,'inaccessible click on '+(this.attrs['aria-label']||this.textContent));
    if(this.onclick)await this.onclick();if(this.handlers.click)await this.handlers.click();
  }
}
const nodes={},views=[],closers=[];
for(const [,tag,attrs] of html.split('<script>')[0].matchAll(/<(\w+)(\s[^<>]*)?>/g)){
  const attr=k=>new RegExp('(?:^|\\s)'+k+'="([^"]*)"').exec(attrs||'')?.[1];
  const id=attr('id'),el=new Element(tag);
  if(id){assert(!nodes[id],'duplicate id '+id);nodes[id]=el;}
  el.hidden=/\bhidden\b/.test(attrs||'');el.disabled=/\bdisabled\b/.test(attrs||'');
  if(attr('data-view')){el.dataset.view=attr('data-view');views.push(el);}
  if(attr('data-close')){el.dataset.close=attr('data-close');closers.push(el);}
}
nodes.returnForm.append(new Element('button'));
const document={hidden:false,get activeElement(){return active;},getElementById:id=>{assert(nodes[id],id);return nodes[id];},
  querySelectorAll:q=>q==='[data-view]'?views:closers,addEventListener(){},
  createElement:tag=>new Element(tag),createDocumentFragment:()=>new Element('fragment')};
function Option(text,value){const el=new Element('option');el.textContent=text;el.value=value;return el;}
const store=()=>{const map=new Map();return {getItem:k=>map.get(k)??null,setItem:(k,v)=>map.set(k,v),removeItem:k=>map.delete(k)};};
const replies=[],calls=[],session=store(),stable=store();
const panelCalls=[],soundSources=[];
let downloads=0;
let fileTest;
const speaker={state:'connected',connected:true,name:'Speaker fixture',volume:30,bands:[2,4],visualizer:'bars',
  playing:false,demoId:0,demoElapsedMs:0,demoDurationMs:44000,demoOutput:'',
  savedSpeaker:'Speaker fixture',relay:false,relayPaused:false};
function panelResponse() {const snapshot={...speaker};return {ok:true,json:async()=>snapshot};}
class BrowserAudio {
  constructor(){this.state='suspended';this.currentTime=0;}
  async resume(){this.state='running';}
  createGain(){return {gain:{value:0},connect(){}};}
  async decodeAudioData(bytes){assert.equal(bytes.byteLength,485144);return {duration:44};}
  createBufferSource(){
    const source={connect(){},disconnect(){},start(when,offset){this.offset=offset;},stop(){this.stopped=true;}};
    soundSources.push(source);return source;
  }
}
class TestFileDecoder {
  constructor(channels,length,rate){assert.equal(rate,22050);}
  async decodeAudioData(){
    const pcm=Float32Array.from({length:12000},(_,i)=>Math.sin(i/9)*0.3);
    return {sampleRate:22050,length:pcm.length,numberOfChannels:1,getChannelData:()=>pcm};
  }
}
const environment={document,navigator:{},window:{addEventListener(){},AudioContext:BrowserAudio,OfflineAudioContext:TestFileDecoder,location:{href:'http://panel.test/music#phone-relay',hash:'#phone-relay'}},Option,crypto:webcrypto,URL,URLSearchParams,TextEncoder,Blob,FormData,
  DOMException,AbortController,Date,performance,btoa,sessionStorage:session,localStorage:stable,
  setInterval:()=>0,setTimeout:(fn,ms)=>{if(ms===450 || ms===200)setImmediate(fn);return 0;},clearTimeout(){},
  fetch:async(url,init)=>{
    if(url.startsWith('http://panel.test:8081/file/')){
      const parts=new URL(url).pathname.split('/'),first=Number(parts[3]);
      assert.equal(Number(parts[2]),fileTest.id);assert.equal(init.credentials,'omit');assert.equal(init.body.type,'text/plain');
      const data=Buffer.from(await init.body.arrayBuffer());
      assert.equal(first,fileTest.next);assert(data.length>0 && data.length<=2560 && data.length%128===0);
      if(!first){fileTest.bytes=data;fileTest.next=1;throw Error('Connection lost after one whole block');}
      if(first===1)assert.deepEqual(data.subarray(0,19*128),fileTest.bytes.subarray(128));
      fileTest.next+=data.length/128;
      if(first===21)throw Error('Reply lost after the complete packet');
      return {ok:true,json:async()=>({...fileTest})};
    }
    if(url==='/api/speaker'){
      assert(!init.headers.Authorization);return panelResponse();
    }
    if(url==='/demo/summer-park.wav'){
      downloads++;assert(!init.headers?.Authorization);
      const bytes=fs.readFileSync('media/summer-park.wav');
      return {ok:true,arrayBuffer:async()=>bytes.buffer.slice(bytes.byteOffset,bytes.byteOffset+bytes.byteLength)};
    }
    if(url.startsWith('/api/speaker/')){
      if(url.startsWith('/api/speaker/file')){
        const u=new URL(url,'http://panel.test'),id=Number(u.searchParams.get('id'));
        assert.equal(init.headers['X-Matrix-Control'],'1');assert(!init.headers.Authorization);
        if(u.pathname.endsWith('/start')){
          fileTest={id,port:8081,next:0,free:24,played:0,total:Number(u.searchParams.get('samples')),cancelled:false};
          speaker.file=true;speaker.playing=true;
        }else {
          assert(!init.method);
          if(fileTest.next===Math.ceil(fileTest.total/249)){fileTest.played=fileTest.total;speaker.file=false;speaker.playing=false;}
        }
        return {ok:true,json:async()=>({...fileTest})};
      }
      assert.equal(init.method,'POST');assert.equal(init.headers['X-Matrix-Control'],'1');assert(!init.headers.Authorization);
      panelCalls.push(url);
      if(url.endsWith('/demo')){
        assert(!speaker.playing);speaker.demoId++;speaker.demoOutput=speaker.connected?'bluetooth':'preview';speaker.playing=true;
      }else if(url.endsWith('/stop')){
        assert.equal(init.body.get('demoId'),String(speaker.demoId));speaker.demoOutput='';speaker.playing=false;
      }else if(url.endsWith('/relay')){
        assert(['0','1'].includes(init.body.get('enabled')));
        speaker.relay=init.body.get('enabled')==='1';speaker.relayPaused=false;
      }else if(url.endsWith('/visualizer'))speaker.visualizer=init.body.get('mode');
      else throw Error('Unexpected panel action '+url);
      return panelResponse();
    }
    const u=new URL(url),call={path:u.pathname.slice(4),params:Object.fromEntries(u.searchParams),method:init.method,body:init.body && JSON.parse(init.body)};
    assert.equal(u.origin,'https://api.spotify.com');calls.push(call);
    const reply=replies.shift();if(!reply)throw Error('Unexpected API call '+call.path);
    assert.equal(call.path,reply.path);
    return reply.data;
  }};
vm.createContext(environment);
const run=code=>vm.runInContext(code,environment);
for(const script of scripts)run(script);
const tick=()=>new Promise(resolve=>setImmediate(resolve));
function answer(path,data,status=200){
  const result={status,ok:status>=200&&status<300,headers:{get:()=> '5'},text:async()=> data===undefined?'':JSON.stringify(data)};
  replies.push({path,data:result});
}
const event={preventDefault(){}};
const id={track:'a'.repeat(22),album:'b'.repeat(22),artist:'c'.repeat(22),playlist:'d'.repeat(22),other:'e'.repeat(22)};
const artist={id:id.artist,name:'Artist One',type:'artist'};
const album={id:id.album,name:'Blue Album',type:'album',artists:[artist],images:[{url:'https://i.scdn.co/image/fixture',width:300}]};
const song={id:id.track,name:'A <Song>',type:'track',artists:[artist],album,duration_ms:120000};
const list={id:id.playlist,name:'My mix',type:'playlist',owner:{id:'listener',display_name:'Listener'}};
const phone={id:'phone',name:'Wired phone',is_active:true,volume_percent:60,supports_volume:true};
const other={id:'other',name:'Other player',volume_percent:70,supports_volume:true};
const current={device:phone,item:song,is_playing:true,progress_ms:6000,actions:{disallows:{}},shuffle_state:false,repeat_state:'off'};
const findAction=(el,label)=>{const child=el.children.find(c=>c.textContent===label);assert(child,'missing action '+label);return child;};
const selectView=key=>views.find(v=>v.dataset.view===key).click();
async function search(q){nodes.searchQuery.value=q;nodes.searchForm.onsubmit(event);await tick();}
function grant(full=true){session.setItem('matrix.spotify.account',JSON.stringify({client:'x',access:'token',refresh:'refresh',expires:Date.now()+60000,...(full?{scope:run('SpotifyRemote.scope')}:{})}));}
function menuButton(){return nodes.results.children[0].children.at(-1);}
function last(path,method){const c=calls.at(-1);assert.equal(c.path,path);assert.equal(c.method,method);return c;}
(async()=>{
  await tick();assert.match(nodes.emptyText.textContent,/Connect Spotify/);assert.match(nodes.panelState.textContent,/Speaker fixture/);
  assert(nodes.filePlay.disabled);
  nodes.musicFile.files=[{name:'fixture.wav',arrayBuffer:async()=>new ArrayBuffer(8)}];
  nodes.musicFile.onchange();assert(!nodes.filePlay.disabled);
  await nodes.filePlay.click();assert.equal(fileTest.total,12000);
  assert.match(nodes.fileStatus.textContent,/Finished fixture.wav/);assert(!nodes.musicFile.disabled);
  assert(nodes.speakerDetails.open);assert(!nodes.phoneRelay.disabled);
  nodes.phoneRelay.checked=true;await nodes.phoneRelay.onchange();
  assert(speaker.relay && nodes.phoneRelay.checked);assert.match(nodes.relayNote.textContent,/Speaker fixture/);
  speaker.relayPaused=true;speaker.connected=false;await run('refreshSpeakerStatus()');
  assert.equal(nodes.lineStart.textContent,'Resume phone relay');assert(!nodes.lineStart.disabled);
  await nodes.lineStart.click();assert(!speaker.relayPaused);
  nodes.phoneRelay.checked=false;await nodes.phoneRelay.onchange();
  speaker.savedSpeaker='';await run('refreshSpeakerStatus()');assert(nodes.phoneRelay.disabled && !nodes.phoneRelay.checked);
  speaker.savedSpeaker='Speaker fixture';speaker.connected=true;await run('refreshSpeakerStatus()');
  // A signed-out visitor can hear the complete demo. Route to exactly one output.
  await nodes.demoPlay.click();assert.equal(speaker.demoOutput,'bluetooth');assert.equal(nodes.demoPlay.textContent,'Stop demo');
  assert.equal(downloads,0);assert.equal(soundSources.length,0);assert.match(nodes.demoStatus.textContent,/Speaker fixture/);
  for(const mode of ['mirror','waterfall','scope','bars']){
    nodes.visualizer.value=mode;await nodes.visualizer.onchange();assert.equal(speaker.visualizer,mode);
  }
  await nodes.demoPlay.click();assert(!speaker.playing);
  speaker.connected=false;speaker.state='off';await run('refreshSpeakerStatus()');
  await nodes.demoPlay.click();assert.equal(downloads,1);assert.equal(soundSources.length,1);
  assert.equal(speaker.demoOutput,'preview');assert.match(nodes.demoStatus.textContent,/this browser/);
  assert(soundSources[0].offset>=0 && soundSources[0].offset<1);
  await nodes.demoPlay.click();assert(soundSources[0].stopped);assert(!speaker.playing);
  await nodes.demoPlay.click();assert.equal(downloads,1);assert.equal(soundSources.length,2);
  speaker.demoId++;await run('refreshSpeakerStatus()');assert(soundSources[1].stopped);
  await nodes.demoPlay.click();delete environment.window.AudioContext;
  await nodes.demoPlay.click();assert.match(nodes.demoStatus.textContent,/LEDs are playing/);assert(!nodes.demoPlay.disabled);
  await nodes.demoPlay.click();speaker.playing=true;await run('refreshSpeakerStatus()');
  assert(nodes.demoPlay.disabled);speaker.playing=false;speaker.connected=true;speaker.state='connected';await run('refreshSpeakerStatus()');
  nodes.musicFile.files=[];nodes.musicFile.onchange();assert(nodes.filePlay.disabled && !nodes.fileDemo.disabled);
  await nodes.fileDemo.click();assert.match(nodes.fileStatus.textContent,/Finished Summer Park/);
  assert.equal(downloads,2);assert.equal(fileTest.next,49);
  assert.equal(calls.length,0);assert(panelCalls.includes('/api/speaker/visualizer'));
  await search('A & B');assert(nodes.accountDialog.open);assert.equal(calls.length,0);nodes.accountDialog.close();
  grant();run('syncAccount()');
  answer('me/player/devices',{devices:[{id:'blocked',is_restricted:true},{name:'No ID'},phone,other]});await run('refreshDevices()');
  assert.deepEqual(nodes.spotifyDevice.options.map(o=>o.value),['','phone','other']);
  answer('me/player',current);await run('refreshPlayer()');assert.equal(nodes.nowTitle.textContent,song.name);
  answer('search',{tracks:{items:[null,song],offset:0,next:'https://api.spotify.com/v1/search?type=track&q=A%26B&offset=10&limit=10'}});
  await search('A & B');assert.deepEqual(last('search','GET').params,{q:'A & B',type:'track',limit:'10'});
  const first=nodes.results.children[0];assert.equal(first.children[1].children[0].textContent,song.name);
  assert.equal(first.children[1].children[0].children.length,0);assert.equal(first.children[0].href,'https://open.spotify.com/track/'+id.track);
  assert.equal(nodes.loadMore.hidden,false);
  answer('search',{tracks:{items:[{...song,name:'Page two'}],next:null}});await nodes.loadMore.click();
  assert.equal(nodes.results.children.length,2);assert.equal(last('search','GET').params.offset,'10');
  const count=calls.length;await first.children[1].children[0].click();assert.equal(calls.length,count);
  assert.equal(active,nodes.spotifyDevice);assert.equal(nodes.playPicked.hidden,false);
  nodes.spotifyDevice.value='phone';nodes.spotifyDevice.onchange();
  assert.equal(calls.length,count);answer('me/player/play',null,204);await nodes.playPicked.click();
  assert.deepEqual(last('me/player/play','PUT').body,{uris:['spotify:track:'+id.track]});assert.equal(calls.at(-1).params.device_id,'phone');
  assert.equal(nodes.playCollection.textContent,'Play 2 songs');
  answer('me/player/play',null,204);await nodes.playCollection.click();
  assert.deepEqual(last('me/player/play','PUT').body,{uris:['spotify:track:'+id.track,'spotify:track:'+id.track]});
  for(const [control,path,method,param,value] of [
    ['playPause','pause','PUT'],['previous','previous','POST'],['next','next','POST'],['shuffle','shuffle','PUT','state','true'],['repeat','repeat','PUT','state','context']]){
    answer('me/player/'+path,null,204);await nodes[control].click();const c=last('me/player/'+path,method);assert.equal(c.params.device_id,'phone');if(param)assert.equal(c.params[param],value);
  }
  for(const [control,path,param,val] of [['seek','seek','position_ms','4000'],['playerVolume','volume','volume_percent','42']]){
    nodes[control].value=val;nodes[control].oninput();answer('me/player/'+path,null,204);await nodes[control].onchange();
    assert.equal(last('me/player/'+path,'PUT').params[param],val);
  }
  nodes.spotifyDevice.value='other';nodes.spotifyDevice.onchange();assert(nodes.next.disabled);assert(!nodes.transfer.hidden);
  answer('me/player',null,204);await nodes.transfer.click();assert.deepEqual(last('me/player','PUT').body,{device_ids:['other'],play:false});
  nodes.spotifyDevice.value='phone';nodes.spotifyDevice.onchange();
  answer('me/library/contains',[false]);await menuButton().click();await tick();
  await findAction(nodes.itemButtons,'Share Spotify link').click();
  assert.equal(nodes.shareUrl.value,'https://open.spotify.com/track/'+id.track);assert(nodes.shareUrl.selected);
  answer('me/library',undefined);await findAction(nodes.itemButtons,'Save to library').click();
  assert.equal(last('me/library','PUT').params.uris,'spotify:track:'+id.track);
  answer('me/library',undefined);await findAction(nodes.itemButtons,'Remove from library').click();last('me/library','DELETE');
  answer('me/player/queue',null,204);await findAction(nodes.itemButtons,'Add to queue').click();
  assert.deepEqual(last('me/player/queue','POST').params,{uri:'spotify:track:'+id.track,device_id:'phone'});
  answer('me/library/contains',[true]);await menuButton().click();await tick();
  answer('me',{id:'listener'});answer('me/playlists',{items:[{...list,id:id.other,owner:{id:'someone else'}}],next:'https://api.spotify.com/v1/me/playlists?offset=50&limit=50'});
  await findAction(nodes.itemButtons,'Add to playlist').click();await tick();assert(nodes.playlistDialog.open);assert(nodes.playlistSubmit.disabled);
  answer('me/playlists',{items:[list],next:null});await nodes.morePlaylists.click();
  assert.deepEqual(nodes.playlistSelect.options.map(x=>x.value),[id.playlist]);
  answer('playlists/'+id.playlist+'/items',{snapshot_id:'1'},201);await nodes.playlistForm.onsubmit(event);
  assert.deepEqual(last('playlists/'+id.playlist+'/items','POST').body,{uris:['spotify:track:'+id.track]});
  answer('me/player/queue',{queue:[song]});await selectView('queue');await tick();assert.match(nodes.results.textContent,/A <Song>/);
  answer('me/tracks',{items:[{track:song}]});await selectView('library');await tick();assert.equal(nodes.results.children.length,1);
  answer('me/albums',{items:[{album}]});await findAction(nodes.filters,'Albums').click();await tick();assert.match(nodes.results.textContent,/Blue Album/);
  answer('me/following',{artists:{items:[artist]}});await findAction(nodes.filters,'Artists').click();await tick();assert.match(nodes.results.textContent,/Artist One/);
  answer('artists/'+id.artist+'/albums',{items:[album]});await nodes.results.children[0].children[1].children[0].click();await tick();assert.equal(nodes.resultsTitle.textContent,artist.name);
  const albumTracks='albums/'+id.album+'/tracks';
  answer(albumTracks,{items:[{...song,is_local:true},{...song,album:undefined}],offset:10});
  await nodes.results.children[0].children[1].children[0].click();await tick();
  answer('me/player/play',null,204);await nodes.results.children[0].children[3].click();
  assert.deepEqual(last('me/player/play','PUT').body,{context_uri:'spotify:album:'+id.album,offset:{position:11}});
  answer('me/player/play',null,204);await nodes.playCollection.click();await tick();
  assert.deepEqual(last('me/player/play','PUT').body,{context_uri:'spotify:album:'+id.album});
  answer('playlists/'+id.playlist,list);await search('https://open.spotify.com/playlist/'+id.playlist);assert.match(nodes.results.textContent,/My mix/);
  answer('playlists/'+id.playlist+'/items',{},403);await nodes.results.children[0].children[1].children[0].click();await tick();
  assert.match(nodes.emptyText.textContent,/play this playlist/);assert.equal(nodes.collectionLink.href,'https://open.spotify.com/playlist/'+id.playlist);
  answer('me/tracks',{items:[]});await selectView('library');await tick();
  answer('me/playlists',{items:[list]});await findAction(nodes.filters,'Playlists').click();await tick();
  await nodes.newPlaylist.click();nodes.playlistName.value='Fresh mix';answer('me/playlists',{id:id.other},201);answer('me/playlists',{items:[list]});
  await nodes.playlistForm.onsubmit(event);await tick();assert.deepEqual(calls.at(-2).body,{name:'Fresh mix',public:false});assert.equal(calls.at(-2).method,'POST');
  // A slow search and an older account must never repaint a newer view.
  let release;replies.push({path:'search',data:new Promise(done=>{release=done;})});
  const slow=run("enterView({area:'search',kind:'track',query:'old'})");
  answer('search',{tracks:{items:[{...song,name:'Latest'}]}});await search('new');
  release({status:200,ok:true,text:async()=>JSON.stringify({tracks:{items:[song]}})});await slow;
  assert.match(nodes.results.textContent,/Latest/);assert.doesNotMatch(nodes.results.textContent,/A <Song>/);
  answer('me/player',null,204);await run('refreshPlayer()');assert.equal(nodes.nowTitle.textContent,'No track playing');assert(nodes.seek.disabled);
  answer('me/player/devices',{devices:[other]});await run('refreshDevices()');assert.equal(nodes.spotifyDevice.value,'');assert(nodes.playPause.disabled);
  grant(false);const before=calls.length;await selectView('library');await tick();assert.match(nodes.emptyText.textContent,/Reconnect/);assert.equal(calls.length,before);
  run('Spotify.logout();accountReset()');assert.equal(run('Spotify.account()'),null);assert.equal(nodes.spotifyDevice.options.length,1);
  assert.equal(replies.length,0);
  console.log('Embedded music remote passed search, pagination, player targeting, transport, library, queue, playlists, stale data and firmware routing checks.');
})().catch(e=>{console.error(e);process.exitCode=1;});
