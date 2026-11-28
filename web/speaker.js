let speakerState = {}, speakerBusy = false, speakerRefreshing = false, speakerTimer = 0;
let speakerOnline=false, demoFeedback='', feedbackError=false;
let monitorContext=null, monitorGain=null, monitorBuffer=null, monitorLoading=null;
let monitorSource=null, monitorSession=0, monitorStart=0, previewOwner=0;
const heatPalette=['#000000','#091023','#0f193f','#17275b','#18376e','#104f79','#0c677e','#0e8281','#239c73','#4fb262','#85c14f','#b9ca47','#e2c343','#faaa45','#ffc775','#fff2ce'];

function demoTime(ms) {
  const sec=Math.max(0,Math.floor(Number(ms)/1000)||0);
  return Math.floor(sec/60)+':'+String(sec%60).padStart(2,'0');
}
function demoMessage(message,error=false) {
  const field=$('demoStatus');
  if(field.textContent!==message)field.textContent=message;
  field.classList.toggle('error',error);
}
function renderMeter(s) {
  const ctx=$('meter').getContext('2d');
  ctx.fillStyle='#0b100e';ctx.fillRect(0,0,64,32);
  if(s.visualizer==='waterfall'){
    const history=s.history || '';
    for(let i=0;i<Math.min(512,history.length);++i){
      const level=parseInt(history[i],16);
      if(level>0){ctx.fillStyle=heatPalette[level];ctx.fillRect((i%16)*4,Math.floor(i/16),4,1);}
    }
    return;
  }
  if(s.visualizer==='scope'){
    ctx.fillStyle='#122328';
    for(let x=0;x<64;x+=8)ctx.fillRect(x,0,1,32);
    for(let y=8;y<32;y+=8)ctx.fillRect(0,y,64,1);
    ctx.fillStyle='#73ffba';
    let previous=s.waveform?.[0] ?? 16;
    for(let x=0;x<64;++x){
      const y=Math.max(0,Math.min(31,s.waveform?.[x] ?? 16));
      ctx.fillRect(x,Math.min(previous,y),1,1+Math.abs(previous-y));previous=y;
    }
    return;
  }
  for(let band=0;band<16;++band){
    const level=Math.max(0,Math.min(32,Number(s.bands?.[band])||0));
    if(s.visualizer==='mirror'){
      for(let y=0;y<Math.ceil(level/2);++y){
        ctx.fillStyle='rgb('+(125+8*y)+','+(52+3*y)+','+(186+4*y)+')';ctx.fillRect(band*4,15-y,3,1);
        ctx.fillStyle='rgb('+(26+3*y)+','+(166+5*y)+','+(208+3*y)+')';ctx.fillRect(band*4,16+y,3,1);
      }
    }else{
      for(let y=0;y<level;++y){
        ctx.fillStyle='rgb('+(32+7*y)+','+(225-4*y)+','+(195-5*y)+')';ctx.fillRect(band*4,31-y,3,1);
      }
    }
  }
}
function updateSpeakerControls() {
  const s = speakerState, state = s.state || 'off';
  updateFileControls(s, speakerOnline, speakerBusy);
  const changing = ['initializing','scanning','connecting','disconnecting'].includes(state);
  const demo=!!s.demoOutput;
  $('demoPlay').disabled=!speakerOnline || speakerBusy || !s.demoDurationMs || (!demo && (s.playing || changing));
  $('demoPlay').textContent=demo?'Stop demo':'Play demo';
  $('visualizer').disabled=!speakerOnline || speakerBusy;
  $('speakerScan').disabled = speakerBusy || changing || s.connected;
  $('speakerDevice').disabled = speakerBusy || s.connected || changing;
  $('speakerConnect').disabled = speakerBusy || s.connected || changing || !$('speakerDevice').value;
  $('speakerDisconnect').disabled = speakerBusy || state === 'off' || state === 'disconnecting';
  const resumeRelay = s.relay && s.relayPaused;
  $('phoneRelay').checked = !!s.relay;
  $('phoneRelay').disabled = !speakerOnline || speakerBusy || (!s.savedSpeaker && !s.relay);
  $('speakerTest').disabled = speakerBusy || !s.connected || s.playing;
  $('lineStart').textContent = resumeRelay ? 'Resume phone relay' : 'Play line input';
  $('lineStart').disabled = !speakerOnline || speakerBusy || (!resumeRelay && (!s.connected || s.playing));
  $('lineStop').disabled = speakerBusy || !s.playing;
  $('showSpectrum').disabled = speakerBusy || !s.playing;
  $('showSpectrum').checked = s.playing ? s.spectrum : true;
}
function renderSpeakerStatus(s) {
  speakerOnline=true; speakerState = s;
  const labels = {off:'Bluetooth is off.', initializing:'Starting ESP32 Bluetooth…',
    scanning:'Scanning for nearby speakers…', connecting:'Connecting to ' + (s.name || 'speaker') + '…',
    disconnecting:'Switching Bluetooth off…', idle:'Select a speaker or scan again.',
    connected:'Connected to ' + (s.name || 'speaker') + (s.demoOutput==='bluetooth' ? ' · Playing Summer Park' : s.file ? ' · Playing a phone file' : s.line ? ' · Playing line input' : s.testing ? ' · Playing test tones' : ''), error:'Bluetooth needs attention.'};
  $('speakerStatus').textContent = s.message || labels[s.state] || '';
  let relayNote = 'Connect your output speaker once to save it.';
  if (s.relayPaused) relayNote = 'Relay paused. Resume it here or restart the panel.';
  else if (s.relay && s.line) relayNote = 'Play music on the phone paired with your panel’s audio receiver.';
  else if (s.relay) relayNote = 'The panel will start line input when '+s.savedSpeaker+' is ready.';
  else if (s.savedSpeaker) relayNote = 'Pair your phone with the receiver wired to the panel. Enable the relay to reconnect to '+s.savedSpeaker+' and start line input automatically.';
  $('relayNote').textContent = relayNote;
  const select = $('speakerDevice'), previous = select.value;
  const devices=(s.devices || []).slice().sort((a,b)=>b.rssi-a.rssi);
  const choices=JSON.stringify(devices.map(d=>[d.name,d.address]));
  if (choices!==select.dataset.choices) {
    select.replaceChildren(new Option('Choose a speaker',''));
    for (const d of devices) select.add(new Option(d.name+' · '+d.address,d.address));
    select.dataset.choices=choices;
  }
  const address=s.connected ? s.address : previous;
  if (select.value!==address) select.value=address;
  if (!select.value) select.selectedIndex=0;
  if (document.activeElement !== $('speakerVolume')) {
    $('speakerVolume').value = s.volume;
    $('speakerVolumeValue').textContent = s.volume + '%';
  }
  $('panelState').textContent=s.connected ? s.name || 'Speaker connected' : s.state==='scanning' ? 'Scanning…' : 'Speaker offline';
  $('panelState').classList.toggle('on',!!s.connected);
  $('visualizer').value=s.visualizer || 'bars';
  const active=!!s.demoOutput;
  $('demoTime').textContent=(active?demoTime(s.demoElapsedMs)+' / ':'')+demoTime(s.demoDurationMs || 44000);
  if(monitorGain)monitorGain.gain.value=Math.max(0,Math.min(100,s.volume ?? 25))/100;
  syncMonitor(s);
  let message;
  if(s.demoOutput==='bluetooth')message='Playing on '+(s.name || 'the Bluetooth speaker')+'.';
  else if(s.demoOutput==='preview') {
    message=monitorSession===s.demoId?'Playing in this browser and on the LEDs.':
      previewOwner===s.demoId?'The LEDs are playing. Connect a Bluetooth speaker for sound.':'The panel is playing the demo.';
  }else if(s.playing)message='Stop the current audio to play the demo.';
  else message=s.connected?'Ready to play on '+(s.name || 'the Bluetooth speaker')+'. No Spotify sign-in needed.':
    'No Spotify sign-in needed. Play here or connect a Bluetooth speaker.';
  demoMessage(demoFeedback || message,!!demoFeedback && feedbackError);
  renderMeter(s);
  updateSpeakerControls();
}
async function refreshSpeakerStatus() {
  clearTimeout(speakerTimer);
  if (speakerRefreshing || document.hidden || phoneFileSession) return;
  speakerRefreshing = true;
  try { renderSpeakerStatus(await request('/api/speaker')); }
  catch (e) { speakerOnline=false;updateSpeakerControls();demoMessage('Panel unreachable. Check your Wi-Fi.',true);$('speakerStatus').textContent=e.message; $('panelState').textContent='Panel unreachable'; $('panelState').classList.remove('on'); }
  finally {
    speakerRefreshing = false;
    if (!document.hidden) speakerTimer=setTimeout(refreshSpeakerStatus,speakerState.file ? 1100 : speakerState.playing ? 350 : 2000);
  }
}
async function speakerAction(action, fields) {
  if (speakerBusy) return;
  speakerBusy = true; updateSpeakerControls();
  try {
    const result = await request('/api/speaker/'+action,{method:'POST',body:fields ? new URLSearchParams(fields) : undefined});
    $('speakerMessage').textContent = result.message || '';
    if(action==='relay')renderSpeakerStatus(result);
    else if(action==='visualizer'){demoFeedback='';feedbackError=false;renderSpeakerStatus(result);}
    else await refreshSpeakerStatus();
  } catch(e) {
    $('speakerMessage').textContent=e.message;
    if(action==='visualizer'){demoFeedback=e.message;feedbackError=true;renderSpeakerStatus(speakerState);}
  }
  finally { speakerBusy=false;updateSpeakerControls(); }
}
function stopMonitor() {
  if(monitorSource){
    monitorSource.onended=null;
    monitorSource.stop();monitorSource.disconnect();monitorSource=null;
  }
  monitorSession=0;
}
async function prepareMonitor() {
  const Context=window.AudioContext || window.webkitAudioContext;
  if(!Context)return false;
  if(!monitorContext){
    monitorContext=new Context();
    monitorGain=monitorContext.createGain();monitorGain.connect(monitorContext.destination);
  }
  // Unlock audio during the tap. Fetch the song before starting the panel clock.
  const resumed=monitorContext.resume();
  if(!monitorBuffer && !monitorLoading){
    const loading=withDeviceRequest(async()=>{
      const controller=new AbortController(),timeout=setTimeout(()=>controller.abort(),14000);
      try{
        const r=await fetch('/demo/summer-park.wav',{signal:controller.signal,redirect:'error',credentials:'same-origin'});
        if(!r.ok)throw Error('Could not load the built-in song.');
        return await r.arrayBuffer();
      }finally{clearTimeout(timeout);}
    }).then(bytes=>monitorContext.decodeAudioData(bytes)).then(buffer=>{monitorBuffer=buffer;});
    monitorLoading=loading;
    const done=()=>{if(monitorLoading===loading)monitorLoading=null;};
    loading.then(done,done);
  }
  let timer;
  try{
    await Promise.race([Promise.all([resumed,monitorLoading]),new Promise((_,reject)=>{
      timer=setTimeout(()=>reject(Error('Browser audio unavailable.')),15000);
    })]);
    return !!monitorBuffer && monitorContext.state==='running';
  }finally{clearTimeout(timer);}
}
function startMonitor(state,latencyMs=0) {
  stopMonitor();
  const offset=Math.max(0,(state.demoElapsedMs+latencyMs)/1000);
  if(!monitorBuffer || offset>=monitorBuffer.duration || monitorContext.state!=='running')return;
  const source=monitorContext.createBufferSource();
  source.buffer=monitorBuffer;source.connect(monitorGain);
  monitorGain.gain.value=Math.max(0,Math.min(100,state.volume ?? 25))/100;
  source.start(0,offset);
  monitorSource=source;monitorStart=monitorContext.currentTime-offset;monitorSession=state.demoId;
  source.onended=()=>{if(monitorSource===source){source.disconnect();monitorSource=null;monitorSession=0;}};
}
function syncMonitor(s) {
  if(!monitorSession)return;
  if(s.demoOutput!=='preview' || s.demoId!==monitorSession){stopMonitor();return;}
  const drift=Math.abs((monitorContext.currentTime-monitorStart)*1000-s.demoElapsedMs);
  if(monitorContext.state==='running' && drift>600)startMonitor(s);
}
async function demoAction() {
  if(speakerBusy)return;
  speakerBusy=true;updateSpeakerControls();demoFeedback='';feedbackError=false;
  try{
    if(speakerState.demoOutput){
      await request('/api/speaker/stop',{method:'POST',body:new URLSearchParams({demoId:speakerState.demoId})});
      stopMonitor();previewOwner=0;
      await refreshSpeakerStatus();
      return;
    }
    let browserReady=false;
    if(!speakerState.connected){
      demoMessage('Preparing the built-in song…');
      try{browserReady=await prepareMonitor();}catch{ /* The board can still play the LED preview. */ }
    }
    const sent=performance.now();
    const state=await request('/api/speaker/demo',{method:'POST'});
    if(state.demoOutput==='preview'){
      previewOwner=state.demoId;
      if(browserReady)startMonitor(state,Math.min(200,(performance.now()-sent)/2));
    }
    renderSpeakerStatus(state);
    await refreshSpeakerStatus();
  }catch(e){
    demoFeedback=e.message;feedbackError=true;demoMessage(e.message,true);
  }finally{speakerBusy=false;updateSpeakerControls();}
}
$('demoPlay').onclick=demoAction;
$('visualizer').onchange=()=>speakerAction('visualizer',{mode:$('visualizer').value});
$('speakerScan').onclick=()=>speakerAction('scan');
$('speakerDevice').onchange=updateSpeakerControls;
$('speakerConnect').onclick=()=>speakerAction('connect',{address:$('speakerDevice').value});
$('speakerDisconnect').onclick=()=>speakerAction('disconnect');
$('speakerTest').onclick=()=>speakerAction('test');
$('phoneRelay').onchange=()=>speakerAction('relay',{enabled:$('phoneRelay').checked?'1':'0'});
$('lineStart').onclick=()=>speakerState.relayPaused ? speakerAction('relay',{enabled:'1'}) : speakerAction('line');
$('lineStop').onclick=()=>speakerAction('stop');
$('showSpectrum').onchange=()=>speakerAction('spectrum',{show:$('showSpectrum').checked?'1':'0'});
$('speakerVolume').oninput=()=>$('speakerVolumeValue').textContent=$('speakerVolume').value+'%';
$('speakerVolume').onchange=()=>speakerAction('volume',{value:$('speakerVolume').value});
document.addEventListener('visibilitychange',()=>{if(!document.hidden)refreshSpeakerStatus();});
function openPhoneRelay() {
  if (['#phone-relay', '#speakerDetails'].includes(window.location.hash)) $('speakerDetails').open = true;
}
window.addEventListener('hashchange', openPhoneRelay);
openPhoneRelay();
refreshSpeakerStatus();
