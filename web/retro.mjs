// The preview reads the same packed artwork as the matrix. Its caller draws the
// time on top in the display's 3 × 5 font.
export function retroScene(bytes){
  const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
  const u16=i=>view.getUint16(i,true),u32=i=>view.getUint32(i,true);
  return {draw(ctx,m,time,text,width){
    const orbit=m.layout===4, desc=u32(4+(orbit?4:0)), count=u16(desc), ms=u16(desc+2);
    const frame=m.motion?Math.floor(m.tick/ms)%count:0, table=desc+1076+frame*28;
    const stop=m.stop||{},a=stop.corol?.seconds??-1,b=stop.seconds??-1;
    const packed=new Uint8Array(bytes.subarray(desc+52,desc+1076));
    function patch(j){
      const p=u32(table+j*4),n=u16(p);
      for(let k=0;k<n;k++){const v=u16(p+2+k*2),i=v>>4,c=v&15;packed[i>>1]=i%2?(packed[i>>1]&240)|c:(packed[i>>1]&15)|(c<<4);}
    }
    const state=s=>s<0?3:s===0?2:s<60?1:0;
    patch(0);if(state(a))patch(state(a));if(state(b))patch(3+state(b));
    const colors=Array.from({length:16},(_,i)=>'#'+[...bytes.slice(desc+4+3*i,desc+7+3*i)].map(v=>v.toString(16).padStart(2,'0')).join(''));
    for(let i=0;i<2048;i++){ctx.fillStyle=colors[i%2?packed[i>>1]&15:packed[i>>1]>>4];ctx.fillRect(i%64,i>>6,1,1);}
    function wait(s){
      if(s<0)return '--:--';
      const mins=Math.floor(s/60),h=Math.floor(mins/60),pad=v=>String(v).padStart(2,'0');
      return mins<100?pad(mins)+':'+pad(s%60):h<10?h+'H'+pad(mins%60):Math.min(99,h)+'H+';
    }
    const center=(v,cx,y,ink)=>text(v,cx-Math.floor(width(v)/2),y,1,colors[ink]);
    center(time,orbit?22:11,orbit?1:10,orbit?5:10);
    center(wait(a),orbit?18:34,orbit?26:20,orbit?7:13);center(wait(b),orbit?46:54,orbit?26:20,orbit?7:13);
  }};
}
