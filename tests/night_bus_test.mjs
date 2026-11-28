import assert from 'node:assert/strict';
import {execFileSync} from 'node:child_process';
import {readFileSync} from 'node:fs';
import {nightBusScene} from '../web/night-bus.mjs';
import {renderDisplay} from '../web/display.mjs';
import {DISPLAY_DATA} from '../web/display-data.mjs';

const rows=execFileSync(process.argv[2],{encoding:'utf8'}).trim().split('\n');
const scene=nightBusScene(readFileSync('media/dernier11.bin'),readFileSync('media/street-designs.bin'));
function render(stop,tick=0,motion=1,hour=8,minute=4) {
  const pixels=new Uint32Array(2048);
  const ctx={fillRect(x,y,w,h) {
    assert([x,y,w,h].every(Number.isInteger) && x>=0 && y>=0 && x+w<=64 && y+h<=32);
    const color=parseInt(this.fillStyle.slice(1),16);
    for(let i=y;i<y+h;++i)pixels.fill(color,i*64+x,i*64+x+w);
  }};
  renderDisplay(ctx,{mode:'clock',layout:2,palette:'classic',motion,tick,hour,minute,stop},scene);
  return pixels;
}
for(const row of rows){
  const [hour,minute,motion,tick,daylight,weather,seconds,atStop,service,c1s,c1at,c1svc,sim,phase,design,expected]=row.split(' ');
  const pixels=render({daylight:+daylight,phase:+phase,design:+design,weather:+weather,seconds:+seconds,atStop:+atStop===1,service,departureMinute:365,corol:{seconds:+c1s,atStop:+c1at===1,service:c1svc,departureMinute:383},simulated:sim==='1'},+tick,+motion,+hour,+minute);
  let hash=2166136261;
  for(const n of pixels)hash=Math.imul(hash^n,16777619)>>>0;
  assert.equal(hash,+expected,row);
}
const stop={daylight:1,weather:61,seconds:450,service:'realtime'};
const slice=(frame,x,y,w,h)=>Array.from({length:h},(_,dy)=>Array.from(frame.subarray((y+dy)*64+x,(y+dy)*64+x+w))).flat();
assert.deepEqual(render(stop,0),render(stop,299));
assert.deepEqual(render(stop,0,0),render(stop,86400000,0));
assert.notDeepEqual(render(stop,0,0),render({...stop,seconds:61},0,0));
assert.notDeepEqual(render(stop),render({...stop,daylight:0}));
assert.notDeepEqual(render(stop),render({...stop,weather:71}));
const morning={daylight:1,phase:2,weather:0,seconds:32000,service:'timetable',departureMinute:365,
               corol:{seconds:120,service:'realtime'}};
const first=render(morning),second=render({...morning,corol:{seconds:-1}});
function checkMinutes(frame,y,ink,label) {
  for(let row=0;row<5;++row){
    const digits=[...label].map(ch=>DISPLAY_DATA.font[ch][row]).join('0');
    const left=Math.floor((15-digits.length)/2);
    const expected='0'.repeat(left)+digits+'0'.repeat(15-left-digits.length);
    const actual=slice(frame,39,y+row,15,1).map(c=>c===ink?'1':'0').join('');
    assert.equal(actual,expected,label+' at row '+row);
  }
}
for(const [seconds,minutes] of [[-1,'--'],[0,'0'],[1,'1'],[59,'1'],[60,'1'],[3599,'60'],[3600,'60'],[3601,'61'],[32552,'543'],[86400,'1440'],[259200,'4320'],[259232,'4321']]){
  const frame=render({...morning,seconds,corol:{seconds,service:'timetable'}});
  checkMinutes(frame,9,0xffcf79,minutes);checkMinutes(frame,15,0xb3efdc,minutes);
  assert.deepEqual(slice(frame,56,8,8,13),slice(first,56,8,8,13));
  assert.equal(frame[20*64+39],0xffbf68);
}
assert.equal(first[20*64+39],0x6ee6b1);
assert(!slice(first,1,0,13,6).includes(0xffc5df));
assert(slice(render({...morning,simulated:true}),1,0,13,6).includes(0xffc5df));
assert.deepEqual(slice(first,39,9,15,6),slice(second,39,9,15,6));
assert.notDeepEqual(slice(first,39,15,15,6),slice(second,39,15,15,6));
assert.notDeepEqual(slice(first,0,21,64,11),slice(second,0,21,64,11));
const fixed=render({...morning,atStop:true,seconds:0}),other=render({...morning,seconds:90,corol:{seconds:0,atStop:true}});
assert.notDeepEqual(slice(fixed,25,20,32,11),slice(other,25,20,32,11));
const on=render(morning,0),dim=render(morning,501);
assert.notDeepEqual(slice(on,15,9,1,7),slice(dim,15,9,1,7));
for(const x of [3,17]){
  const brightDigits=slice(on,x,9,11,7),softDigits=slice(dim,x,9,11,7);
  assert(softDigits.includes(0xc0b29d));
  assert.deepEqual(brightDigits.map(c=>c===0xffedd1),softDigits.map(c=>c===0xc0b29d));
}
for(const daylight of [0,1]) {
  const ambient={daylight,phase:daylight?4:0,weather:3,seconds:-1};
  const sky=new Set(),fox=new Set(),rabbit=new Set();
  for(let frame=0;frame<160;++frame){
    const pixels=render(ambient,300*frame);
    sky.add(slice(pixels,39,0,25,6).join());fox.add(slice(pixels,31,20,32,10).join());
    rabbit.add(slice(pixels,4,17,25,10).join());
  }
  assert(fox.size>30 && rabbit.size>30);
  if(!daylight)assert(sky.size>15);
}
// Each part of a clear day has its own sky and moving motif in the open air above the roof.
const hues=new Set();
for(let phase=0;phase<6;++phase){
  const ambient={...morning,phase,daylight:phase===0?0:1};
  const frames=new Set();
  for(let i=0;i<48;i++)frames.add(slice(render(ambient,i*600),0,0,64,4).join());
  assert(frames.size>=5,'sky motion '+phase);
  hues.add(render(ambient)[0]);
  for(const weather of [3,45,61,73,95])assert.notDeepEqual(render(ambient),render({...ambient,weather}));
}
assert.equal(hues.size,6);
for(const phase of [0,1,2,3,4,5]){
  for(const weather of [0,2,3,45,61,73,95]){
    const sky=new Set(),stations=new Set();
    for(let design=0;design<=7;design++){
      const frame=render({...morning,design,phase,weather,daylight:+(phase!==0),seconds:-1,corol:{seconds:480}});
      sky.add(slice(frame,0,0,64,4).join());stations.add(slice(frame,0,8,64,24).join());
      checkMinutes(frame,9,0xffcf79,'--');checkMinutes(frame,15,0xb3efdc,'8');
    }
    assert.equal(sky.size,8,'distinct skies for phase '+phase+', weather '+weather);
    assert.equal(stations.size,8);
  }
}
console.log(rows.length+' firmware/browser scenes match including six animated skies, simulated weather, compact clock and both route signs.');
