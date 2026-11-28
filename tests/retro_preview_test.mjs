import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {execFileSync} from 'node:child_process';
import {renderDisplay} from '../web/display.mjs';
import {retroScene} from '../web/retro.mjs';
const bytes=readFileSync('media/retro-radio.bin'),scene=retroScene(bytes);
const reference=execFileSync(process.argv[2]),rgb=new Uint32Array(2048);
const ctx={fillStyle:'#000000',fillRect(x,y,w,h){
  for(let j=y;j<y+h;j++)for(let i=x;i<x+w;i++)rgb[j*64+i]=parseInt(this.fillStyle.slice(1),16);
}};
let at=0;
for(const layout of [3,4])for(const c1 of [-1,0,15,222,6000])for(const seconds of [-1,0,35,496])
  for(const tick of [0,3901,8900]){
    renderDisplay(ctx,{mode:'clock',layout,hour:18,minute:42,motion:1,tick,palette:'classic',stop:{seconds,corol:{seconds:c1}}},scene);
    for(let i=0;i<2048;i++){
      const b=reference[at+48+(i>>1)],ink=i%2?b&15:b>>4;
      assert.equal(rgb[i],reference.readUIntBE(at+3*ink,3),[layout,c1,seconds,tick,i].join('/'));
    }
    at+=1072;
  }
assert.equal(at,reference.length);
console.log('Retro radio: 120 native/web comparisons and Spotify playback states passed.');
