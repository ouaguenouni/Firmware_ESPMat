import {DISPLAY_DATA} from './display-data.mjs';
export function pixelWidth(text, scale=1) {
  return [...text].reduce((w,c)=>w+((DISPLAY_DATA.font[c]||DISPLAY_DATA.font['?'])[0].length+1)*scale,0)-(text.length?scale:0);
}
export function renderDisplay(c, m, street) {
  const palette = DISPLAY_DATA.palettes[m.palette] || DISPLAY_DATA.palettes.neon;
  const [bg,fg] = palette;
  const rect=(x,y,w,h,col)=>{c.fillStyle=col;c.fillRect(x,y,w,h);};
  const text=(t,x,y,scale,col)=>{
    for(const ch of t){const rows=DISPLAY_DATA.font[ch]||DISPLAY_DATA.font['?'];
      rows.forEach((row,dy)=>[...row].forEach((bit,dx)=>{if(bit==='1')rect(x+dx*scale,y+dy*scale,scale,scale,col);}));
      x+=(rows[0].length+1)*scale;
    }
  };
  const centre=(t,y,scale,col)=>text(t,Math.trunc((64-pixelWidth(t,scale))/2),y,scale,col);
  rect(0,0,64,32,bg);
  const time=m.hour<0?'--:--':`${String(m.hour).padStart(2,'0')}:${String(m.minute).padStart(2,'0')}`;
  if(m.layout===3||m.layout===4){
    if(street)street.draw(c,m,time,text,pixelWidth);else centre(time,12,1,fg);
    return;
  }
  if(m.layout===2){
    const stop=m.stop||{};
    if(street)street.draw(c,stop,m.tick,m.motion);
    const pulse=m.hour>=0 && m.motion && m.tick%1000>=500;
    const ink=m.palette==='classic'?'#ffedd1':fg;
    const rgb=parseInt(ink.slice(1),16);
    const clockInk=pulse?'#'+(rgb-((rgb&0xfcfcfc)>>>2)).toString(16).padStart(6,'0'):ink;
    let x=3;
    for(const ch of time){
      const colon=ch===':';
      DISPLAY_DATA.font[ch].forEach((row,r)=>[...row].forEach((bit,col)=>{
        if(bit==='1')rect(x+[0,2,3][col],9+[0,1,3,4,6][r],colon || col===1?1:2,r%2?2:1,colon && pulse?'#344850':clockInk);
      }));
      x+=colon?2:6;
    }
    const row=(bus,y,ink)=>{
      const value=bus.seconds>=0?String(Math.ceil(bus.seconds/60)):'--';
      text(value,39+Math.floor((15-pixelWidth(value))/2),y,1,ink);
      if(['timetable','realtime'].includes(bus.service))rect(39,y+5,1,1,bus.service==='realtime'?'#6ee6b1':'#ffbf68');
    };
    row(stop,9,'#ffcf79');row(stop.corol||{},15,'#b3efdc');
    if(stop.simulated){rect(1,0,13,6,'#422d45');text('SIM',2,0,1,'#ffc5df');}
    return;
  }
}
