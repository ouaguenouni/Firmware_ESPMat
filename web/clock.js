function renderClock(){renderLivePreview();}
$('clockPlay').onclick=()=>liveAction({mode:deviceLive==='clock'?'off':'clock'},'Display mode updated.');

let nightBusPreview, nightBusLoading=false, nightBusRetryAt=0;
let retroPreview,retroLoading=false,retroRetryAt=0;
function getRetroPreview(){
  if(retroPreview||retroLoading||performance.now()<retroRetryAt)return retroPreview;
  retroLoading=true;
  withDeviceRequest(async()=>{
    const controller=new AbortController(),timer=setTimeout(()=>controller.abort(),8000);
    try{
      const r=await fetch('/art/retro-radio.bin',{signal:controller.signal,cache:'no-store'});
      if(!r.ok)throw Error('Artwork unavailable.');
      retroPreview=retroScene(new Uint8Array(await r.arrayBuffer()));
    }finally{clearTimeout(timer);}
  }).catch(()=>{retroRetryAt=performance.now()+5000;}).finally(()=>{retroLoading=false;});
}
function getNightBusPreview(){
  if(nightBusPreview || nightBusLoading || performance.now()<nightBusRetryAt)return nightBusPreview;
  nightBusLoading=true;
  withDeviceRequest(async()=>{
    async function artwork(path){
      const controller=new AbortController(),timer=setTimeout(()=>controller.abort(),8000);
      try {
        const response=await fetch(path,{signal:controller.signal,cache:'no-store'});
        if(!response.ok)throw new Error('Artwork unavailable.');
        return new Uint8Array(await response.arrayBuffer());
      }finally{clearTimeout(timer);}
    }
    const atlas=await artwork('/art/dernier11.bin');
    nightBusPreview=nightBusScene(atlas,await artwork('/art/street-designs.bin'));
  }).catch(()=>{nightBusRetryAt=performance.now()+5000;message('Could not load the Acacias preview.',true);})
    .finally(()=>{nightBusLoading=false;});
}

function streetAtReport(stop,elapsed) {
  const sim=stop.simulation;
  if(sim){
    const age=sim.elapsed+elapsed;
    const bus=minutes=>{
      const left=minutes*60-age;
      const first=(sim.startMinute+minutes)*60;
      if(left>1200 && (first>=86400 || (sim.startMinute<300 && first>=18000)))return {seconds:-1,atStop:false,service:'overnight'};
      return {seconds:left> -30?Math.max(0,left):-1,atStop:left<=0 && left> -30,service:'simulation'};
    };
    return {...stop,...bus(sim.line11Minutes),corol:bus(sim.corolMinutes),simulated:true,
      clockSeconds:(sim.startMinute*60+age)%86400,daylight:sim.daylight,phase:sim.phase,
      weather:sim.weather>=0?sim.weather:stop.weather,design:sim.design??stop.design??0};
  }
  const advance=bus=>{
    const next={...bus};
    if(bus?.seconds>=0)next.seconds=Math.max(0,bus.seconds-elapsed);
    if(elapsed>=(bus?.seconds>=1200?900:180) || (bus?.seconds>=0 && elapsed>bus.seconds+(bus.atStop?35:0))) {
      next.seconds=-1;next.service='unknown';next.atStop=false;
    }
    return next;
  };
  return {...advance(stop),corol:advance(stop.corol)};
}

let simDirty=false, simSignature='', simPending=false, designDirty=false;
$('streetDesign').onchange=()=>{
  designDirty=true;selectGiftClock();renderLivePreview();
};
function presetMinute(phase){
  const stop=liveReport.acacias||{},rise=stop.sunrise??25200,set=stop.sunset??68400,mid=(rise+set)/2;
  return Math.round([2*3600,rise,(rise+mid)/2,mid,(mid+set)/2,set][phase]/60);
}
$('simMoment').onchange=()=>{
  if($('simMoment').value!=='')$('simTime').value=clockInputTime(presetMinute(+$('simMoment').value));
  simDirty=true;
};
$('simTime').oninput=()=>{$('simMoment').value='';};
function syncSimulation(sim,savedDesign){
  if(!designDirty)$('streetDesign').value=String(sim?.design??savedDesign);
  const signature=sim?[sim.startMinute,sim.line11Minutes,sim.corolMinutes,sim.weather,sim.design].join(','):'live';
  if(signature!==simSignature){
    if(sim){
      $('simulation').open=true;
      if(!simDirty){
        $('simTime').value=clockInputTime(sim.startMinute);
        const choice=[...$('simMoment').options].find(o=>o.value!=='' && presetMinute(+o.value)===sim.startMinute);
        $('simMoment').value=choice?.value||'';
        $('simWeather').value=sim.weather>=0?String(sim.weather):'live';
        $('sim11').value=sim.line11Minutes;$('simC1').value=sim.corolMinutes;
      }
    }
    $('simLive').hidden=!sim;simSignature=signature;
  }
  const moment=sim && [...$('simMoment').options].find(o=>o.value===String(sim.phase));
  $('simState').textContent=sim?(moment?moment.textContent+' · ':'')+'Simulation en cours sur la matrice.':'';
}
async function sendStreet(action){
  if(simPending)return;
  const design=$('streetDesign').value;
  let path='/api/stop-preview',fields={time:'live'};
  if(action==='simulate')fields={time:$('simTime').value,line11:$('sim11').value,corol:$('simC1').value,weather:$('simWeather').value,design};
  if(action==='save'){path='/api/stop-design';fields={design};}
  const controls=[$('streetDesign'),$('designLive'),$('simApply'),$('simLive')];
  simPending=true;controls.forEach(control=>control.disabled=true);liveEpoch++;
  try {
    await request(path,{method:'POST',body:new URLSearchParams(fields)});
    simDirty=false;designDirty=false;simSignature='';
    if(action!=='live'){selectGiftClock();liveAppearance.clock.layout='night_bus';}
    await refreshStatus();
    message(action==='save'?'Décor enregistré pour le direct.':action==='live'?'Horloge et passages en direct.':'Simulation lancée sur la matrice.');
  } catch(error){message(error.message,true);}
  finally{simPending=false;controls.forEach(control=>control.disabled=false);}
}
$('simForm').oninput=()=>{simDirty=true;};
$('simForm').onsubmit=e=>{e.preventDefault();sendStreet('simulate');};
$('simLive').onclick=()=>sendStreet('live');
$('designLive').onclick=()=>sendStreet('save');
