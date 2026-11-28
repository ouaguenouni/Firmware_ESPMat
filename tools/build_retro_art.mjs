// Build the RET1 atlas used by RetroDisplay.h from the editable animations.
import { execFileSync } from 'node:child_process';
import { readFileSync, writeFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { motel, orbite, microsillon, vinylTurnFrames } from '../media/retro-art/overlays.mjs';

const art = new URL('../media/retro-art/', import.meta.url);
const { columns, scenes } = JSON.parse(readFileSync(new URL('scenes.json', art)));
const { font } = JSON.parse(readFileSync(new URL('../web/display.json', import.meta.url)));
const width = 64, height = 32, pixels = width * height;
// This order is part of the RET1 file format read by the radio.
const atlasScenes = [['motel', motel], ['orbite', orbite], ['microsillon', microsillon]];

function brush(frame, palette) {
  function rect(x, y, w, h, colour) {
    const ink = palette.indexOf(colour);
    if (ink < 0 || x < 0 || y < 0 || x+w > width || y+h > height) throw Error('Invalid overlay rectangle');
    for (let row = y; row < y+h; row++) frame.fill(ink, row*width+x, row*width+x+w);
  }
  const dot = (x, y, colour) => rect(x, y, 1, 1, colour);
  function line(x1, y1, x2, y2, colour) {
    const steps = Math.max(Math.abs(x2-x1), Math.abs(y2-y1));
    if (!steps) return dot(x1, y1, colour);
    for (let n=0; n<=steps; n++) dot(x1+Math.round((x2-x1)*n/steps), y1+Math.round((y2-y1)*n/steps), colour);
  }
  function centered(label, cx, y, colour) {
    const letters = [...label].map(ch => font[ch]);
    const length = letters.reduce((n, rows) => n+rows[0].length+1, -1);
    let x = cx - Math.floor(length/2);
    for (const rows of letters) {
      rows.forEach((row, dy) => [...row].forEach((bit, dx) => { if (bit === '1') dot(x+dx, y+dy, colour); }));
      x += rows[0].length+1;
    }
  }
  return { rect, dot, line, centered };
}

const header = Buffer.alloc(16);
header.write('RET1');
const parts = [header], patches = new Map();
let length = header.length;
function append(bytes) {
  const offset = length;
  parts.push(bytes);
  length += bytes.length;
  return offset;
}
function patch(after, before) {
  const changes = [];
  for (let i=0; i<pixels; i++) if (after[i] !== before[i]) changes.push(i*16+after[i]);
  const bytes = Buffer.alloc(2+2*changes.length);
  bytes.writeUInt16LE(changes.length);
  changes.forEach((value, i) => bytes.writeUInt16LE(value, 2+2*i));
  const key = bytes.toString('base64');
  if (!patches.has(key)) patches.set(key, append(bytes));
  return patches.get(key);
}

for (const [index, [id, draw]] of atlasScenes.entries()) {
  const { frames, ms, palette } = scenes[id];
  const names = Object.keys(palette), colours = Object.values(palette).map(hex => parseInt(hex.slice(1),16));
  if (colours.length !== 16 || new Set(colours).size !== 16) throw Error(id+' needs 16 distinct colours');
  const sheet = fileURLToPath(new URL(id+'.png',art));
  const png = readFileSync(sheet);
  const sheetWidth = columns * width, sheetHeight = Math.ceil(frames / columns) * height;
  if (png.readUInt32BE(16) !== sheetWidth || png.readUInt32BE(20) !== sheetHeight) {
    throw Error(id+' needs a PNG sheet of '+sheetWidth+' × '+sheetHeight+' pixels');
  }
  const rgb = execFileSync('ffmpeg', ['-v','error','-i',sheet,
    '-frames:v','1','-f','rawvideo','-pix_fmt','rgb24','pipe:1'], { maxBuffer: 3*1024*1024 });
  if (rgb.length !== sheetWidth*sheetHeight*3) throw Error('Incomplete RGB data for '+id);
  function render(t, c1=300, onze=400) {
    const frame = new Uint8Array(pixels);
    for (let i=0; i<pixels; i++) {
      const x = (t%columns)*width + i%width, y = Math.floor(t/columns)*height + Math.floor(i/width);
      const ink = colours.indexOf(rgb.readUIntBE(3*(y*sheetWidth+x),3));
      if (ink < 0) throw Error(id+' contains a colour outside its palette at '+x+','+y);
      frame[i] = ink;
    }
    draw(brush(frame,names), { c1,onze }, t);
    return frame;
  }
  const vinyl = id === 'microsillon', stride = vinyl ? 1 : 2;
  const count = vinyl ? vinylTurnFrames : Math.ceil(frames/stride);
  const descriptor = Buffer.alloc(1076+count*28);
  header.writeUInt32LE(append(descriptor), 4+index*4);
  descriptor.writeUInt16LE(count); descriptor.writeUInt16LE(ms*stride,2);
  colours.forEach((colour,i) => descriptor.writeUIntBE(colour,4+i*3,3));
  const base = render(0);
  for (let i=0; i<pixels; i+=2) descriptor[52+i/2] = (base[i]<<4)|base[i+1];
  for (let n=0; n<count; n++) {
    const t=n*stride, normal=render(t), offsets=[patch(normal,base)];
    for (const route of ['c1','onze']) for (const seconds of [30,0,null]) {
      const variant=vinyl ? normal : render(t, route==='c1' ? seconds : 300, route==='onze' ? seconds : 400);
      offsets.push(patch(variant,normal));
    }
    offsets.forEach((offset,slot) => descriptor.writeUInt32LE(offset,1076+(n*7+slot)*4));
  }
}
writeFileSync(new URL('../media/retro-radio.bin', import.meta.url), Buffer.concat(parts));
console.log('Atlas rétro, '+length+' octets.');
