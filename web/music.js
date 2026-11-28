'use strict';

const types = {track:'tracks', album:'albums', artist:'artists', playlist:'playlists'};
const searchFilters = {track:'Songs', artist:'Artists', album:'Albums', playlist:'Playlists'};
const libraryFilters = {liked:'Liked songs', lists:'Playlists', albums:'Albums', following:'Artists', recent:'Recently played'};
const libraryPaths = {liked:'me/tracks', lists:'me/playlists', albums:'me/albums', following:'me/following', recent:'me/player/recently-played'};
const libraryScopes = {liked:'user-library-read', lists:'playlist-read-private', albums:'user-library-read', following:'user-follow-read', recent:'user-read-recently-played'};
let view={area:'search',kind:'track',query:''}, parents=[], entries=[], more=null;
let viewRevision=0, reading=false, paging=false, toastTimer=0;
let devices=[], playback=null, deviceRevision=0, playerRevision=0, playerBusy=false, playerTimer=0;
let playStamp=0, lastPlayerRead=0, lastDeviceRead=0, deviceReadPending=false, playerReadPending=false;
let waitingItem=null, seekEditing=false, volumeEditing=false, queryTimer=0;
let formBusy=false, menuRevision=0, pickerRevision=0, pickerNext=null, pickerBusy=false, pickerTrack=null, profile=null;

function element(tag,cls,text) {
  const el=document.createElement(tag);
  if(cls)el.className=cls;
  if(text!==undefined)el.textContent=text;
  return el;
}
function button(label,action,cls='') {
  const el=element('button',cls,label);el.type='button';if(action)el.addEventListener('click',action);return el;
}
function link(label,href,cls='') {
  const el=element('a',cls,label);el.href=href;el.target='_blank';el.rel='noopener noreferrer';return el;
}
function seconds(ms) {
  const s=Math.floor(Math.max(0,Number(ms)||0)/1000);
  return Math.floor(s/60)+':'+String(s%60).padStart(2,'0');
}
function notice(message,bad=false) {
  clearTimeout(toastTimer);
  const el=$('notice');el.textContent=message;el.classList.toggle('error',bad);el.hidden=false;
  toastTimer=setTimeout(()=>{el.hidden=true;},bad?7000:3600);
}
function dialog(id) {const el=$(id);if(!el.open)el.showModal();}
function closeDialog(id) {const el=$(id);if(el.open)el.close();}
function setText(id,value) {$(id).textContent=value || '';}
function external(item) {return 'https://open.spotify.com/'+item.type+'/'+item.id;}
function photo(images) {
  const options=(Array.isArray(images)?images:[]).filter(x=>x && typeof x.url==='string');
  const candidate=options.find(x=>x.width>=120 && x.width<=360) || options[0];
  if(!candidate)return '';
  try {const u=new URL(candidate.url);return u.protocol==='https:' && !u.username && !u.password ? u.href : '';} catch{return '';}
}
function artwork(el,url) {
  if(el.dataset.src===url)return;
  el.dataset.src=url;el.replaceChildren(element('span','','♪'));
  if(!url)return;
  const image=element('img');image.alt='';image.loading='lazy';image.referrerPolicy='no-referrer';
  image.onerror=()=>{if(el.dataset.src===url)el.replaceChildren(element('span','','♪'));};
  el.replaceChildren(image);image.src=url;
}
function catalogItem(raw,parent=null) {
  if(!raw || raw.is_local || !/^[A-Za-z0-9]{22}$/.test(raw.id||''))return null;
  const type=raw.type;
  if(!Object.hasOwn(types,type) && type!=='episode')return null;
  const artists=Array.isArray(raw.artists)?raw.artists:[];
  const artistList=artists.filter(a=>a && a.name).map(a=>({name:a.name,id:a.id}));
  const album=raw.album || (parent?.type==='album'?parent:null);
  const images=raw.images || album?.images;
  const owner=raw.owner?.display_name || '';
  const subtitle=type==='artist'?'Artist':type==='playlist'?(owner || 'Playlist'):
    type==='episode'?(raw.show?.name || 'Episode'):artistList.map(a=>a.name).join(', ');
  return {id:raw.id, type, uri:'spotify:'+type+':'+raw.id,name:raw.name || 'Untitled',
    subtitle,artists:artistList,album,images,art:photo(images),ms:raw.duration_ms || 0,
    playable:raw.is_playable!==false && !raw.restrictions?.reason,
    owner:raw.owner?.id || ''};
}
function accountDialog(message='') {
  $('spotifyClient').value=Spotify.account()?.client || Spotify.client();
  $('returnForm').hidden=!Spotify.pending();
  setText('accountStatus',message);
  setText('accountNote',Spotify.account()?'This browser tab is connected. Reconnect to grant library and playlist permissions or switch accounts.':'Use the Premium account on your playback device.');
  setText('connectButton',Spotify.account()?'Reconnect Spotify':'Connect Spotify');
  $('unlink').hidden=!Spotify.account();
  dialog('accountDialog');
}
function requireScopes(scopes=[]) {
  if(Spotify.has(scopes))return true;
  accountDialog(Spotify.account()?'Reconnect to grant access for this feature.':'Connect Spotify to continue.');
  return false;
}
function syncAccount() {
  const linked=!!Spotify.account();
  setText('openAccount',linked?'Account':'Connect Spotify');
  $('unlink').hidden=!linked;$('refreshDevices').disabled=!linked;
}
function accountReset() {
  ++viewRevision;++deviceRevision;++playerRevision;++menuRevision;++pickerRevision;
  deviceReadPending=playerReadPending=false;devices=[];playback=null;profile=null;lastPlayerRead=lastDeviceRead=0;
  parents=[];waitingItem=null;playerBusy=false;seekEditing=volumeEditing=false;
  clearTimeout(playerTimer);clearTimeout(queryTimer);
  closeDialog('itemDialog');closeDialog('playlistDialog');
  $('spotifyDevice').replaceChildren(new Option('Choose a player',''));delete $('spotifyDevice').dataset.choices;
  $('spotifyCallback').value='';$('returnForm').hidden=!Spotify.pending();
  syncAccount();renderPlayer();
}
async function accountWork(job) {
  if(formBusy)return;
  formBusy=true;$('connectButton').disabled=true;$('returnForm').querySelector('button').disabled=true;
  try {await job();}
  catch(e){setText('accountStatus',e.message);}
  finally{formBusy=false;$('connectButton').disabled=false;$('returnForm').querySelector('button').disabled=false;syncAccount();}
}
async function finishLogin(url) {
  await Spotify.finish(url);
  accountReset();closeDialog('accountDialog');notice('Spotify connected.');
  enterView(view);refreshDevices();refreshPlayer();
}
function handleFailure(e) {
  if(e.name==='AbortError')return;
  if(!Spotify.account() && $('openAccount').textContent==='Account') {
    accountReset();enterView(view);
  }
}
document.querySelectorAll('[data-close]').forEach(b=>b.addEventListener('click',()=>closeDialog(b.dataset.close)));
$('openAccount').onclick=()=>accountDialog();
$('connectForm').onsubmit=e=>{e.preventDefault();accountWork(async()=>{
  await Spotify.begin($('spotifyClient').value);
  $('returnForm').hidden=false;setText('accountStatus','Finish sign-in on Spotify, then return here.');
});};
$('returnForm').onsubmit=e=>{e.preventDefault();accountWork(()=>finishLogin($('spotifyCallback').value.trim()));};
window.addEventListener('message',e=>Spotify.callbackMessage(e,url=>accountWork(()=>finishLogin(url))));
$('unlink').onclick=()=>{Spotify.logout();accountReset();closeDialog('accountDialog');enterView({area:'search',kind:'track',query:''});notice('Account disconnected from this tab.');};

function viewChrome() {
  document.querySelectorAll('[data-view]').forEach(b=>b.setAttribute('aria-pressed',String(b.dataset.view===view.area)));
  const filters=$('filters');filters.replaceChildren();
  const pasted=view.area==='search' && SpotifyRemote.parseItem(view.query);
  if(!view.detail && !pasted && view.area!=='queue') {
    const labels=view.area==='search'?searchFilters:libraryFilters;
    for(const [kind,label] of Object.entries(labels)) {
      const pick=button(label,()=>{parents=[];enterView({...view,kind});});
      pick.setAttribute('aria-pressed',String(view.kind===kind));filters.append(pick);
    }
  }
  const title=view.detail?.name || (view.area==='queue'?'Up next':view.area==='library'?libraryFilters[view.kind]:pasted?'Spotify link':searchFilters[view.kind]);
  setText('resultsTitle',title);
  $('browseBack').hidden=!parents.length;
  $('newPlaylist').hidden=!!view.detail || view.area!=='library' || view.kind!=='lists';
  $('refreshView').hidden=view.area!=='queue';
  updateCollectionPlay();
  $('collectionLink').hidden=!view.detail;
  if(view.detail)$('collectionLink').href=external(view.detail);
}
function visibleSongs() {return entries.filter(item=>item.type==='track' && item.playable).slice(0,100);}
function updateCollectionPlay() {
  const list=!view.detail && ((view.area==='search' && view.kind==='track') || (view.area==='library' && ['liked','recent'].includes(view.kind)));
  const count=list?visibleSongs().length:0;
  $('playCollection').hidden=view.detail?!view.detail.playable:count<2;
  setText('playCollection',view.detail?'Play collection':'Play '+count+' songs');
}
function openDetail(item) {
  parents.push({...view});enterView({...view,detail:item});
}
function routeForView() {
  const item=view.detail;
  if(item){
    if(item.type==='artist')return 'artists/'+item.id+'/albums?limit=20';
    if(item.type==='album')return 'albums/'+item.id+'/tracks?limit=30';
    return 'playlists/'+item.id+'/items?limit=30';
  }
  if(view.area==='queue')return 'me/player/queue';
  if(view.area==='library')return libraryPaths[view.kind]+(view.kind==='following'?'?type=artist&limit=20':'?limit=20');
  const direct=SpotifyRemote.parseItem(view.query);
  if(direct)return types[direct.type]+'/'+direct.id;
  if(!view.query)return null;
  if(/^https?:\/\/|^spotify:/i.test(view.query))throw Error('Use a Spotify song, album, artist or playlist link, or search by name.');
  return 'search?'+new URLSearchParams({q:view.query,type:view.kind,limit:'10'});
}
function unpack(data,path) {
  if(view.area==='queue' && !view.detail)
    return {rows:(data?.queue || []).map(x=>catalogItem(x)).filter(Boolean),next:null};
  if(view.area==='search' && !view.detail && SpotifyRemote.parseItem(view.query))
    return {rows:[catalogItem(data)].filter(Boolean),next:null};
  let page=data;
  if(!view.detail && view.area==='search')page=data?.[types[view.kind]];
  if(!view.detail && view.area==='library' && view.kind==='following')page=data?.artists;
  const rows=[];
  for(const [i,entry] of (page?.items || []).entries()){
    const raw=entry?.item ?? entry?.track ?? (entry?.type ? entry : entry?.album);
    const item=catalogItem(raw,view.detail);
    if(!item)continue;
    if(item.type==='track' && view.detail && ['album','playlist'].includes(view.detail.type))
      item.offset=(page.offset || 0)+i;
    rows.push(item);
  }
  return {rows,next:Spotify.nextPage(path,page?.next)};
}
function renderEntries(rows) {
  const frag=document.createDocumentFragment();
  for(const item of rows){
    const li=element('li','result'), thumb=link('',external(item),'thumb');artwork(thumb,item.art);
    thumb.setAttribute('aria-label','Open '+item.name+' in Spotify');
    const info=element('div','item-info');
    const collection=['album','artist','playlist'].includes(item.type);
    const name=collection?button(item.name,()=>openDetail(item)):item.type==='track' && item.playable?
      button(item.name,()=>playItem(item)):link(item.name,external(item));
    name.title=collection?'Browse '+item.name:name.tagName==='BUTTON'?'Play '+item.name:'Open in Spotify';
    info.append(name,element('small','',item.subtitle || item.type));li.append(thumb,info);
    li.append(element('span','result-time',item.ms?seconds(item.ms):''));
    const play=button('',()=>playItem(item),'row-play');play.append(element('span','triangle'));
    play.setAttribute('aria-label','Play '+item.name);play.title='Play '+item.name;
    play.disabled=!item.playable || item.type==='episode'; // Episode links still open in Spotify.
    const menu=button('•••',()=>openItemMenu(item),'row-menu');
    menu.setAttribute('aria-label','Options for '+item.name);menu.title='More options';
    li.append(play,menu);frag.append(li);
  }
  $('results').append(frag);
}
function placeholder(text) {
  $('empty').hidden=!text;setText('emptyText',text);
}
function emptyMessage() {
  if(view.area==='queue')return 'The Spotify queue is empty.';
  if(view.detail)return 'No available items in this collection.';
  if(view.area==='library')return 'No music in this part of your library yet.';
  return 'No matches. Try another name or search filter.';
}
async function readView(append=false) {
  if(append && (paging || reading || !more))return;
  const rev=viewRevision;
  if(append)paging=true;else reading=true;
  $('loadMore').disabled=true;
  try {
    if(!Spotify.account()){placeholder('Connect Spotify to browse and play music.');return;}
    if(view.area==='library' && !Spotify.has([libraryScopes[view.kind]])) {
      placeholder('Reconnect Spotify in Account to open this part of your library.');return;
    }
    const path=append?more:routeForView();
    if(!path){placeholder('Search by song, artist, album or playlist.');return;}
    if(!append)placeholder('Loading…');
    const data=await Spotify.api('GET',path);
    if(rev!==viewRevision)return;
    const page=unpack(data,path);more=page.next;
    entries.push(...page.rows);renderEntries(page.rows);
    updateCollectionPlay();
    placeholder(entries.length?'':emptyMessage());
    $('loadMore').hidden=!more;
    if(view.area==='queue')setText('browseNote',playback?.device?.name?'Queue on '+playback.device.name:'Queue for your active Spotify player.');
  }catch(e){
    if(rev!==viewRevision)return;
    handleFailure(e);
    if(rev!==viewRevision || e.name==='AbortError')return;
    const message=e.status===403 && view.detail?.type==='playlist'?'Spotify shares the track list for playlists you own or collaborate on. You can play this playlist or open it in Spotify.':e.message;
    if(!append)placeholder(message);else setText('browseNote',message);
  }finally{
    if(rev===viewRevision){reading=paging=false;$('loadMore').disabled=false;}
  }
}
function enterView(next) {
  clearTimeout(queryTimer);++viewRevision;view=next;more=null;entries=[];paging=reading=false;
  $('results').replaceChildren();$('loadMore').hidden=true;setText('browseNote','');
  viewChrome();return readView();
}
document.querySelectorAll('[data-view]').forEach(b=>b.addEventListener('click',()=>{
  parents=[];const area=b.dataset.view;
  const next=area==='search'?{area,kind:'track',query:$('searchQuery').value.trim()}:{area,kind:area==='library'?'liked':'queue'};
  enterView(next);
  if(!Spotify.account() && area!=='search')accountDialog();
}));
$('searchForm').onsubmit=e=>{
  e.preventDefault();parents=[];
  const kind=view.area==='search' && !view.detail?view.kind:'track';
  const query=$('searchQuery').value.trim();
  enterView({area:'search',kind,query});
  if(query && !Spotify.account())accountDialog('Connect Spotify to search for “'+query+'”.');
};
$('browseBack').onclick=()=>{if(parents.length)enterView(parents.pop());};
$('loadMore').onclick=()=>readView(true);
$('refreshView').onclick=()=>enterView(view);
$('playCollection').onclick=()=>{
  if(view.detail)return playItem(view.detail);
  const songs=visibleSongs();
  if(songs.length)return launch(songs.length+' songs',{uris:songs.map(item=>item.uri)});
};

$('searchQuery').oninput=()=>{
  clearTimeout(queryTimer);
  const query=$('searchQuery').value.trim();
  if(!Spotify.account() || (query && query.length<2))return;
  queryTimer=setTimeout(()=>{
    if(query===$('searchQuery').value.trim() && !(view.area==='search' && !view.detail && query===view.query)){
      const kind=view.area==='search' && !view.detail?view.kind:'track';
      parents=[];enterView({area:'search',kind,query});
    }
  },450);
};

function chosenDevice() {
  return devices.find(d=>d.id===$('spotifyDevice').value);
}
function currentTime() {
  const duration=playback?.item?.duration_ms || 0;
  const advance=playback?.is_playing ? performance.now()-playStamp : 0;
  return Math.min(duration,Math.max(0,(playback?.progress_ms || 0)+advance));
}
function renderTime() {
  if(!seekEditing){
    const value=currentTime();
    $('seek').value=Math.floor(value);setText('elapsed',seconds(value));
  }
  setText('duration',seconds(playback?.item?.duration_ms));
}
function renderPlayer() {
  const selected=chosenDevice(), linked=!!Spotify.account(), active=playback?.device;
  const targetActive=!!(selected && selected.id===active?.id);
  const controls=!!selected && !playerBusy && linked;
  const disallows=playback?.actions?.disallows || {};
  const item=catalogItem(playback?.item);
  const playing=!!playback?.is_playing, ownPlaying=targetActive && playing;
  const state=playing?'Playing':playback?.item?'Paused':'Idle';
  setText('playingState',state);
  $('playingState').classList.toggle('on',playing);
  setText('nowTitle',item?.name || playback?.item?.name || (playback?.currently_playing_type==='ad'?'Advertisement':'No track playing'));
  setText('nowArtist',item?.subtitle || '');
  artwork($('nowCover'),item?.art || '');
  $('nowLink').hidden=!item;if(item)$('nowLink').href=external(item);
  $('nowOptions').hidden=!item;
  $('seek').max=Math.max(1,playback?.item?.duration_ms || 0);
  $('seek').disabled=!controls || !targetActive || !playback?.item?.duration_ms || !!disallows.seeking;
  renderTime();
  const action=ownPlaying?'Pause':'Resume playback';
  $('playPause').setAttribute('aria-label',action);$('playPause').title=action;
  $('playGlyph').className=ownPlaying?'pause-glyph':'triangle';
  $('playPause').disabled=!controls || (!!active && !targetActive) || (ownPlaying?!!disallows.pausing:!!disallows.resuming);
  $('previous').disabled=!controls || !targetActive || !!disallows.skipping_prev;
  $('next').disabled=!controls || !targetActive || !!disallows.skipping_next;
  $('shuffle').disabled=!controls || !targetActive || !!disallows.toggling_shuffle;
  $('shuffle').setAttribute('aria-pressed',String(!!playback?.shuffle_state));
  const repeat=playback?.repeat_state || 'off';
  setText('repeat','Repeat '+(repeat==='context'?'all':repeat==='track'?'one':'off'));
  $('repeat').setAttribute('aria-pressed',String(repeat!=='off'));
  $('repeat').disabled=!controls || !targetActive || nextRepeat()===repeat;
  $('transfer').hidden=!selected || targetActive;
  $('transfer').disabled=!controls;
  $('playPicked').hidden=!waitingItem;
  $('playPicked').disabled=!controls;
  if(waitingItem)setText('playPicked','Play '+waitingItem.name);
  const volume=targetActive?active.volume_percent:selected?.volume_percent;
  const supports=(targetActive?active.supports_volume:selected?.supports_volume)!==false;
  $('playerVolume').disabled=!controls || !supports || !Number.isFinite(volume);
  if(!volumeEditing){
    $('playerVolume').value=Number.isFinite(volume)?volume:0;
    setText('volumeValue',supports && Number.isFinite(volume)?volume+'%':'—');
  }
  let note='Choose the phone or computer where Spotify will play.';
  if(linked && !devices.length && lastDeviceRead)
    note='Play a track in Spotify on your phone or computer, then refresh players.';
  else if(selected)
    note=(targetActive?'Active player: ':'Selected: ')+selected.name+
      (active && !targetActive?' · Active on '+active.name:'');
  else if(active)note='Active on '+active.name+'. Choose a player to control it.';
  setText('deviceNote',note);
}
function nextRepeat() {
  const current=playback?.repeat_state || 'off', rules=playback?.actions?.disallows || {};
  const states=['off','context','track'], old=states.indexOf(current);
  for(let step=1;step<=2;step++){
    const mode=states[(old+step)%3];
    if((current==='track' || mode==='track') && rules.toggling_repeat_track)continue;
    if((current==='context' || mode==='context') && rules.toggling_repeat_context)continue;
    return mode;
  }
  return current;
}
async function refreshDevices(manual=false) {
  if(document.hidden || !Spotify.account() || deviceReadPending || (!manual && Date.now()<Spotify.retryAt))return;
  const rev=++deviceRevision;
  deviceReadPending=true;lastDeviceRead=Date.now();$('refreshDevices').disabled=true;
  try {
    const response=await Spotify.api('GET','me/player/devices');if(rev!==deviceRevision)return;
    const unique=new Map();
    for(const d of response?.devices || []){
      if(d.id && !d.is_restricted)unique.set(d.id,d);
    }
    devices=[...unique.values()];
    const select=$('spotifyDevice'), preferred=Spotify.selected();
    const signature=JSON.stringify(devices.map(d=>[d.id,d.name,d.is_active]));
    if(select.dataset.choices!==signature){
      select.replaceChildren(new Option('Choose a player',''));
      for(const d of devices)select.add(new Option(d.name+(d.is_active?' · active':''),d.id));
      select.dataset.choices=signature;
    }
    select.value=unique.has(preferred)?preferred:'';
    renderPlayer();
  } catch(e){
    if(rev===deviceRevision){handleFailure(e);if(e.name!=='AbortError')setText('deviceNote',e.message);}
  } finally{if(rev===deviceRevision){deviceReadPending=false;$('refreshDevices').disabled=!Spotify.account();}}
}
async function refreshPlayer() {
  if(document.hidden || !Spotify.account() || playerReadPending || playerBusy || Date.now()<Spotify.retryAt)return;
  const rev=++playerRevision;
  playerReadPending=true;lastPlayerRead=Date.now();
  try {
    const state=await Spotify.api('GET','me/player?additional_types=track,episode');
    if(rev!==playerRevision)return;
    playback=state;playStamp=performance.now();renderPlayer();
  } catch(e){
    if(rev===playerRevision){handleFailure(e);if(e.name!=='AbortError')setText('playingState',e.status===429?'Try later':'Unavailable');}
  } finally{if(rev===playerRevision)playerReadPending=false;}
}
function aimAtPlayer() {
  $('spotifyDevice').focus();$('spotifyDevice').scrollIntoView({block:'center',behavior:'smooth'});
}
function playbackBody(item) {
  if(item.type!=='track')return {context_uri:item.uri};
  if(Number.isInteger(item.offset) && view.detail && ['album','playlist'].includes(view.detail.type))
    return {context_uri:view.detail.uri,offset:{position:item.offset}};
  return {uris:[item.uri]};
}
async function playerCommand(action,{method='PUT',params={},body,message=''}={}) {
  if(!requireScopes(['user-modify-playback-state']) || playerBusy)return false;
  const selected=chosenDevice();
  if(!selected){notice('Choose your Spotify player first.');aimAtPlayer();return false;}
  const epoch=Spotify.generation;
  playerBusy=true;++playerRevision;playerReadPending=false;clearTimeout(playerTimer);renderPlayer();
  try {
    const transfer=action==='transfer';
    const path=transfer?'me/player':'me/player/'+action+'?'+new URLSearchParams({...params,device_id:selected.id});
    await Spotify.api(method,path,transfer?{device_ids:[selected.id],play:!!playback?.is_playing}:body);
    if(epoch!==Spotify.generation)return false;
    if(message)notice(message);
    if(playback?.device?.id===selected.id){
      if(action==='pause' || (action==='play' && !body)){
        playback.progress_ms=currentTime();playStamp=performance.now();playback.is_playing=action==='play';
      }
      if(action==='shuffle')playback.shuffle_state=params.state;
      if(action==='repeat')playback.repeat_state=params.state;
    }
    if(action==='volume'){selected.volume_percent=Number(params.volume_percent);if(playback?.device?.id===selected.id)playback.device.volume_percent=selected.volume_percent;}
    if(action==='seek' && playback?.device?.id===selected.id){playback.progress_ms=Number(params.position_ms);playStamp=performance.now();}
    playerTimer=setTimeout(()=>{refreshPlayer();if(transfer)refreshDevices();},650);
    if(action==='queue' && view.area==='queue' && !view.detail)enterView(view);
    return true;
  } catch(e){handleFailure(e);if(e.name!=='AbortError')notice(e.message,true);return false;}
  finally{if(epoch===Spotify.generation){playerBusy=false;renderPlayer();}}
}
async function launch(name,body) {
  if(!requireScopes(['user-modify-playback-state']))return;
  if(!chosenDevice()){
    waitingItem={name,body};renderPlayer();aimAtPlayer();notice('Choose a player, then press Play '+name+'.');return;
  }
  waitingItem=null;await playerCommand('play',{body,message:'Starting '+name+' on '+chosenDevice().name+'.'});
}
function playItem(item) {if(item.playable && item.type!=='episode')return launch(item.name,playbackBody(item));}
$('spotifyDevice').onchange=()=>{Spotify.setSelected($('spotifyDevice').value);renderPlayer();};
$('refreshDevices').onclick=()=>refreshDevices(true);
$('playPicked').onclick=()=>{if(waitingItem)return launch(waitingItem.name,waitingItem.body);};
$('nowOptions').onclick=()=>{const item=catalogItem(playback?.item);if(item)openItemMenu(item);};
$('transfer').onclick=()=>playerCommand('transfer',{message:'Playback transferred.'});
$('playPause').onclick=()=>playerCommand(playback?.is_playing && playback?.device?.id===chosenDevice()?.id?'pause':'play');
$('previous').onclick=()=>playerCommand('previous',{method:'POST'});
$('next').onclick=()=>playerCommand('next',{method:'POST'});
$('shuffle').onclick=()=>playerCommand('shuffle',{params:{state:!playback?.shuffle_state}});
$('repeat').onclick=()=>playerCommand('repeat',{params:{state:nextRepeat()}});
$('seek').oninput=()=>{seekEditing=true;setText('elapsed',seconds($('seek').value));};
$('seek').onchange=()=>{const position=$('seek').value;seekEditing=false;return playerCommand('seek',{params:{position_ms:position}});};
$('seek').onblur=()=>{seekEditing=false;renderTime();};
$('playerVolume').oninput=()=>{volumeEditing=true;setText('volumeValue',$('playerVolume').value+'%');};
$('playerVolume').onchange=()=>{const value=$('playerVolume').value;volumeEditing=false;return playerCommand('volume',{params:{volume_percent:value}});};
$('playerVolume').onblur=()=>{volumeEditing=false;renderPlayer();};

function pollPlayback() {
  if(document.hidden || !Spotify.account())return;
  renderTime();
  const now=Date.now();
  if(now<Spotify.retryAt)return;
  if(now-lastPlayerRead>(playback?.is_playing?12000:20000))refreshPlayer();
  if(now-lastDeviceRead>60000)refreshDevices();
}
document.addEventListener('visibilitychange',()=>{if(!document.hidden){pollPlayback();}});
setInterval(pollPlayback,1000);

function menuCurrent(rev){return rev===menuRevision && $('itemDialog').open;}
async function libraryButton(item,rev) {
  const playlist=item.type==='playlist';
  const needed=playlist?['playlist-read-private','playlist-modify-public']:['user-library-read','user-library-modify'];
  const action=button('Save to library',null);
  $('itemButtons').append(action);
  if(!Spotify.has(needed)){
    action.textContent='Connect library access';
    action.onclick=()=>{closeDialog('itemDialog');requireScopes(needed);};
    return;
  }
  const params=new URLSearchParams({uris:item.uri}), path='me/library?'+params;
  action.disabled=true;
  try{
    const flags=await Spotify.api('GET','me/library/contains?'+params);
    if(!menuCurrent(rev))return;
    if(typeof flags?.[0]!=='boolean')throw Error('Spotify could not check this library item.');
    let saved=flags[0];
    const label=()=>{action.textContent=saved?'Remove from library':'Save to library';};
    label();action.disabled=false;
    action.onclick=async()=>{
      if(action.disabled)return;
      action.disabled=true;
      try{
        await Spotify.api(saved?'DELETE':'PUT',path);
        if(!menuCurrent(rev))return;
        saved=!saved;label();setText('itemStatus',saved?'Saved to your library.':'Removed from your library.');
        if(view.area==='library' && !view.detail)enterView(view);
      }catch(e){if(menuCurrent(rev)){handleFailure(e);setText('itemStatus',e.message);}}
      finally{if(menuCurrent(rev))action.disabled=false;}
    };
  }catch(e){if(menuCurrent(rev)){handleFailure(e);setText('itemStatus',e.message);}}
}
function openItemMenu(item) {
  const rev=++menuRevision, actions=$('itemButtons');
  setText('itemTitle',item.name);setText('itemSubtitle',item.subtitle);setText('itemStatus','');
  actions.replaceChildren();$('shareField').hidden=true;
  dialog('itemDialog');
  if(item.type==='track' || item.type==='episode'){
    const queue=button('Add to queue',async()=>{
      closeDialog('itemDialog');
      await playerCommand('queue',{method:'POST',params:{uri:item.uri},message:'Added '+item.name+' to the queue.'});
    });
    queue.disabled=!item.playable;actions.append(queue);
    actions.append(button('Add to playlist',()=>{closeDialog('itemDialog');openPlaylistDialog(item);}));
  }
  if(['track','album','playlist','episode'].includes(item.type))libraryButton(item,rev);
  const related=[];
  if(item.album){const album=catalogItem(item.album);if(album)related.push(album);}
  for(const a of item.artists){
    const artist=catalogItem({...a,type:'artist'});if(artist)related.push(artist);
  }
  for(const parent of related)actions.append(button('View '+parent.type+' · '+parent.name,()=>{
    closeDialog('itemDialog');openDetail(parent);
  }));
  const url=external(item);
  actions.append(button('Share Spotify link',async()=>{
    if(typeof navigator.share==='function'){
      try{await navigator.share({title:item.name,url});return;}catch(e){if(e.name==='AbortError')return;}
    }
    if(!menuCurrent(rev))return;
    if(navigator.clipboard?.writeText){
      try{await navigator.clipboard.writeText(url);if(menuCurrent(rev))setText('itemStatus','Spotify link copied.');return;}catch{}
    }
    if(!menuCurrent(rev))return;
    $('shareField').hidden=false;$('shareUrl').value=url;$('shareUrl').focus();$('shareUrl').select();
    setText('itemStatus','Copy the selected Spotify link.');
  }),link('Open in Spotify ↗',url));
}
function pickerCurrent(rev){return rev===pickerRevision && $('playlistDialog').open;}
function updatePicker() {
  $('morePlaylists').hidden=!pickerTrack || !pickerNext;
  $('morePlaylists').disabled=pickerBusy;
  $('playlistSubmit').disabled=pickerBusy || !!(pickerTrack && !$('playlistSelect').value);
}
async function readPlaylistChoices() {
  if(pickerBusy || !pickerNext)return;
  const rev=pickerRevision,path=pickerNext;
  pickerBusy=true;updatePicker();setText('playlistStatus','Loading your playlists…');
  try{
    if(!profile){
      const me=await Spotify.api('GET','me');if(!pickerCurrent(rev))return;
      if(!me?.id)throw Error('Spotify could not identify your playlists.');
      profile=me.id;
    }
    const page=await Spotify.api('GET',path);if(!pickerCurrent(rev))return;
    const select=$('playlistSelect');
    for(const p of page?.items || []){
      if(p?.owner?.id===profile && /^[A-Za-z0-9]{22}$/.test(p.id))
        select.add(new Option(p.name || 'Untitled playlist',p.id));
    }
    pickerNext=Spotify.nextPage(path,page?.next);
    setText('playlistStatus',select.options.length?'':pickerNext?'No playlists you own on this page. Load more to continue.':'Create a playlist in Your library first.');
  }catch(e){if(pickerCurrent(rev)){handleFailure(e);setText('playlistStatus',e.message);}}
  finally{if(pickerCurrent(rev)){pickerBusy=false;updatePicker();}}
}
function openPlaylistDialog(item=null) {
  const scopes=item?['playlist-read-private','user-read-private','playlist-modify-private','playlist-modify-public']:['playlist-modify-private'];
  if(!requireScopes(scopes))return;
  ++pickerRevision;pickerBusy=false;pickerTrack=item;pickerNext=item?'me/playlists?limit=50':null;
  $('playlistSelect').replaceChildren();$('playlistName').value='';$('playlistName').required=!item;
  $('playlistPicker').hidden=!item;$('playlistNameGroup').hidden=!!item;
  setText('playlistTitle',item?'Add '+item.name+' to a playlist':'Create a private playlist');
  setText('playlistSubmit',item?'Add to playlist':'Create playlist');setText('playlistStatus','');
  dialog('playlistDialog');updatePicker();
  if(item)readPlaylistChoices();else $('playlistName').focus();
}
$('playlistSelect').onchange=updatePicker;
$('morePlaylists').onclick=readPlaylistChoices;
$('newPlaylist').onclick=()=>openPlaylistDialog();
$('playlistForm').onsubmit=async e=>{
  e.preventDefault();if(pickerBusy)return;
  const rev=pickerRevision,track=pickerTrack,playlist=$('playlistSelect').value,name=$('playlistName').value.trim();
  if(track && !/^[A-Za-z0-9]{22}$/.test(playlist))return;
  if(!track && (!name || name.length>100)){setText('playlistStatus','Enter a playlist name between 1 and 100 characters.');return;}
  pickerBusy=true;updatePicker();setText('playlistStatus','');
  try{
    if(track)await Spotify.api('POST','playlists/'+playlist+'/items',{uris:[track.uri]});
    else await Spotify.api('POST','me/playlists',{name,public:false});
    if(!pickerCurrent(rev))return;
    closeDialog('playlistDialog');notice(track?'Added '+track.name+' to the playlist.':'Created '+name+'.');
    if(!track || view.detail?.id===playlist)enterView(view);
  }catch(error){if(pickerCurrent(rev)){handleFailure(error);setText('playlistStatus',error.message);}}
  finally{if(pickerCurrent(rev)){pickerBusy=false;updatePicker();}}
};

syncAccount();renderPlayer();enterView(view);
if(Spotify.account()){refreshDevices();refreshPlayer();}
if(Spotify.pending())accountDialog('Finish your pending Spotify sign-in or connect again.');
