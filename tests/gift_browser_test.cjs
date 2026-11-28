const fs=require('fs'),assert=require('node:assert/strict');
const {chromium}=require('playwright');
(async()=>{
 const browser=await chromium.launch({headless:true});const page=await browser.newPage({viewport:{width:390,height:844}});
 const html=fs.readFileSync('web/preview.html','utf8'),requests=[],errors=[];page.on('pageerror',e=>errors.push(e.message));
 const appearance={global:'neon',clock:{palette:'global',layout:'large',motion:'subtle'},weather:{palette:'global',layout:'icon',motion:'subtle'},youtube:{palette:'global',layout:'rotate',motion:'subtle'}};
 let simulation=null,design=0;const previews=[],savedDesigns=[];
 let gift={name:'Inge',message:'ADHD future millionaire',surprises:'ONE MORE TRACK',month:10,day:9,birthYear:1994,seconds:15,studio:false,nightEnabled:false,nightStart:1320,nightEnd:480,nightDim:8,focusMinutes:25,overlay:-1,tick:0,age:32,timer:{running:false,paused:false,leftMs:0,totalMs:0}};
 await page.route('http://matrix.test/**',async route=>{
  const req=route.request(),path=new URL(req.url()).pathname;
  if(path==='/' || path==='/inge')return route.fulfill({contentType:'text/html',body:html});
  let data={ok:true};
  if(path==='/api/status')data={width:64,height:32,connected:true,ip:'192.168.1.39',hostname:'matrix.local',ssid:'Test',brightness:30,live:'clock',displayMode:1,theme:'neon',appearance,gift,clockSynced:true,clockLocal:'21:02:28',acacias:{seconds:-1,service:'overnight',weather:3,daylight:0,phase:0,sunrise:28320,sunset:60480,atStop:false,corol:{seconds:180,service:'realtime',atStop:false},simulation,design}};
  if(path==='/api/stop-design'){
   assert.equal(req.headers()['x-matrix-control'],'1');design=+new URLSearchParams(req.postData()).get('design');
   savedDesigns.push(design);appearance.clock.layout='night_bus';simulation=null;
  }
  if(path==='/api/stop-preview'){
   assert.equal(req.headers()['x-matrix-control'],'1');
   const fields=Object.fromEntries(new URLSearchParams(req.postData()));previews.push(fields);
   if(fields.time==='live')simulation=null;
   else {
    const [h,m]=fields.time.split(':').map(Number);
    simulation={startMinute:h*60+m,line11Minutes:+fields.line11,corolMinutes:+fields.corol,elapsed:0,daylight:1,phase:h>15?5:3,weather:fields.weather==='live'?-1:+fields.weather,design:+fields.design};
    appearance.clock.layout='night_bus';
   }
  }
  if(path==='/api/gift'){
   assert.equal(req.headers()['x-matrix-control'],'1');const body=JSON.parse(req.postData());requests.push(body);gift={...gift,...body};
   if(body.action==='studio')gift.studio=true;
   if(body.action==='birthday')gift.overlay=2;
   if(body.action==='night_bus')appearance.clock.layout='night_bus';
   if(body.action==='focus_start'){gift.overlay=4;gift.timer={running:true,paused:false,leftMs:body.focusMinutes*60000,totalMs:body.focusMinutes*60000};}
   if(body.action==='focus_pause')gift.timer.paused=true;
   if(body.action==='focus_resume')gift.timer.paused=false;
   if(body.action==='dismiss'){gift.overlay=-1;gift.timer.running=false;}
  }
  await route.fulfill({contentType:'application/json',body:JSON.stringify(data)});
 });
 try{
  await page.goto('http://matrix.test/');await page.locator('#tab-studio').click();assert.equal(requests.length,0);
  assert.equal(await page.locator('#giftBirthday').inputValue(),'10-09');assert.equal(await page.locator('#giftBirthYear').inputValue(),'1994');
  await page.locator('#giftMessage').fill('ADHD future millionaire!');await page.evaluate(()=>refreshStatus());assert.equal(await page.locator('#giftMessage').inputValue(),'ADHD future millionaire!');
  await page.getByRole('button',{name:'Save gift settings',exact:true}).click();await page.getByText('Inge’s settings saved.',{exact:true}).waitFor();
  assert.equal(requests.at(-1).message,'ADHD future millionaire!');assert.equal(requests.at(-1).day,9);assert.equal(requests.at(-1).month,10);
  await page.getByRole('button',{name:'Le dernier 11',exact:true}).click();
  await page.waitForFunction(()=>liveReport.gift?.overlay===-1 && liveReport.appearance.clock.layout==='night_bus' && !!nightBusPreview);
  assert.equal(requests.at(-1).action,'night_bus');
  assert.equal(await page.locator('#giftPreview').inputValue(),'-1');
  await page.locator('#tab-clock').click();assert.equal(await page.locator('#clockLayout').inputValue(),'night_bus');
  assert(await page.locator('#acaciasStatus').isVisible());assert.match(await page.locator('#acaciasStatus').textContent(),/Acacias.*--.*service terminé/);
  assert.match(await page.locator('#corolStatus').textContent(),/Corol C1.*Glaïeuls.*3 min.*temps réel/);
  await page.goto('http://matrix.test/inge#simulation');
  await page.waitForFunction(()=>tab==='clock' && liveReport.clockSynced && $('simulation').open);
  assert.equal(previews.length,0);assert(await page.locator('#simLive').isHidden());
  assert.equal(await page.locator('#streetDesign option').count(),8);
  await page.locator('#streetDesign').selectOption('3');await page.evaluate(()=>refreshStatus());
  assert.equal(await page.locator('#streetDesign').inputValue(),'3');assert.equal(savedDesigns.length,0);
  await page.locator('#simMoment').selectOption('5');assert.equal(await page.locator('#simTime').inputValue(),'16:48');
  await page.locator('#simMoment').selectOption('1');assert.equal(await page.locator('#simTime').inputValue(),'07:52');
  await page.locator('#simTime').fill('12:34');assert.equal(await page.locator('#simMoment').inputValue(),'');
  await page.locator('#simWeather').selectOption('73');await page.locator('#sim11').fill('4321');await page.locator('#simC1').fill('0');
  await page.locator('#simApply').click();assert.equal(previews.length,0);
  await page.locator('#sim11').fill('120');await page.locator('#simApply').click();
  await page.waitForFunction(()=>liveReport.acacias?.simulation?.startMinute===754 && !$('simLive').hidden);
  assert.deepEqual(previews.at(-1),{time:'12:34',line11:'120',corol:'0',weather:'73',design:'3'});
  assert.match(await page.locator('#acaciasStatus').textContent(),/120 min.*simulation/);
  assert.match(await page.locator('#corolStatus').textContent(),/0 min.*à quai/);
  assert(await page.evaluate(()=>streetAtReport(liveReport.acacias,30).corol.seconds===-1 && streetAtReport(liveReport.acacias,30).weather===73 && liveReport.acacias.weather===3));
  await page.reload();await page.waitForFunction(()=>$('simTime').value==='12:34' && !$('simLive').hidden);
  assert.equal(await page.locator('#simWeather').inputValue(),'73');
  assert.equal(await page.locator('#streetDesign').inputValue(),'3');assert.equal(design,0);
  await page.locator('#sim11').fill('8');await page.evaluate(()=>refreshStatus());
  assert.equal(await page.locator('#sim11').inputValue(),'8');assert.equal(previews.length,1);
  await page.locator('#simLive').click();await page.waitForFunction(()=>!liveReport.acacias.simulation && $('simLive').hidden);
  assert.deepEqual(previews.at(-1),{time:'live'});assert.match(await page.locator('#acaciasStatus').textContent(),/--.*service terminé/);
  assert.equal(await page.locator('#streetDesign').inputValue(),'0');
  await page.locator('#streetDesign').selectOption('7');await page.locator('#designLive').click();
  await page.waitForFunction(()=>liveReport.acacias?.design===7 && !$('designLive').disabled);
  assert.deepEqual(savedDesigns,[7]);await page.goto('http://matrix.test/inge#decors');
  await page.waitForFunction(()=>tab==='clock' && $('simulation').open && $('streetDesign').value==='7');
  await page.locator('#streetDesign').selectOption('2');await page.locator('#simApply').click();
  await page.waitForFunction(()=>liveReport.acacias?.simulation?.design===2);
  await page.locator('#designLive').click();await page.waitForFunction(()=>liveReport.acacias?.design===2 && !liveReport.acacias?.simulation);
  await page.locator('#tab-studio').click();
  await page.locator('#giftBirthdayPlay').click();await page.evaluate(()=>deviceRequests);assert.equal(requests.at(-1).action,'birthday');
  await page.locator('#giftFocusMinutes').fill('45');await page.locator('#giftFocusStart').click();await page.evaluate(()=>deviceRequests);assert.equal(requests.at(-1).focusMinutes,45);
  await page.locator('#giftFocusPause').click();await page.evaluate(()=>deviceRequests);assert(gift.timer.paused);
  await page.locator('#giftFocusResume').click();await page.evaluate(()=>deviceRequests);assert(!gift.timer.paused);
  await page.locator('#giftNight').check();await page.locator('#giftNightDim').fill('0');
  await page.getByRole('button',{name:'Save gift settings',exact:true}).click();await page.evaluate(()=>deviceRequests);assert(gift.nightEnabled);assert.equal(gift.nightDim,0);
  await page.locator('#giftStart').click();await page.evaluate(()=>deviceRequests);assert(gift.studio);
  await page.locator('#giftDismiss').click();await page.evaluate(()=>deviceRequests);assert.equal(gift.overlay,-1);
  await page.locator('#giftBirthday').fill('');await page.getByRole('button',{name:'Save gift settings',exact:true}).click();await page.evaluate(()=>deviceRequests);assert.equal(gift.day,0);assert.equal(gift.month,0);
  assert(await page.evaluate(()=>document.documentElement.scrollWidth<=innerWidth));assert.deepEqual(errors,[]);
  console.log('Gift browser: simulated street, return to live minutes, birthday, studio, focus, night dimming and mobile layout passed.');
 }finally{await browser.close();}
})().catch(e=>{console.error(e);process.exit(1);});
