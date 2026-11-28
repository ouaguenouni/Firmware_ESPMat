// The atlas and both palettes are the same bytes the ESP32 reads from flash.
function streetDesigns(bytes){
  if(!bytes)return [];
  const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
  if(view.getUint32(0)!==0x4b443031 || bytes[4]!==7)throw new Error('Invalid street collection.');
  const color=at=>'#'+Array.from(bytes.subarray(at,at+3),v=>v.toString(16).padStart(2,'0')).join('');
  return Array.from({length:bytes[4]},(_,i)=>{
    const start=view.getUint16(5+2*i,true),end=view.getUint16(7+2*i,true);
    if(end>bytes.length || end<=start+264+136)throw new Error('Incomplete street design.');
    const palette=Array.from({length:32},(_,j)=>color(start+3*j));
    const bands=Array.from({length:56},(_,j)=>color(start+96+3*j));
    const runs=[];
    let p=start+264;
    for(let y=0;y<32;y++)for(let x=0;x<64;){
      const run=bytes[p++],w=(run>>4)+1,index=run&15;
      if(p>end-136 || x+w>64)throw new Error('Invalid street row.');
      if(index)runs.push([x,y,w,index]);
      x+=w;
    }
    if(p!==end-136)throw new Error('Invalid animation offset.');
    return {bands,draw(rect,day,beat){
      const offset=day?16:0;
      for(const [x,y,w,index] of runs)rect(x,y,w,1,palette[offset+index]);
      const f=p+34*(Math.floor(beat/2)%4);
      for(let j=0;j<64;j++){
        const pair=bytes[f+2+(j>>1)],index=(j%2?pair:pair>>4)&15;
        if(index)rect(bytes[f]+j%8,bytes[f+1]+(j>>3),1,1,palette[offset+index]);
      }
    }};
  });
}
export function nightBusScene(bytes,alternatives) {
  const designs=streetDesigns(alternatives);
  const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
  if(view.getUint32(0)!==0x41433133)throw new Error('Invalid Acacias artwork.');
  const colors=bytes[4], count=bytes[5];
  const palettes=[0,1].map(day=>Array.from({length:colors},(_,index)=>{
    const at=6+3*(day*colors+index);
    return '#'+Array.from(bytes.slice(at,at+3),v=>v.toString(16).padStart(2,'0')).join('');
  }));
  const sprites=Array.from({length:count},(_,i)=>{
    let p=view.getUint16(6+6*colors+2*i,true);
    const w=bytes[p++],h=bytes[p++],runs=[];
    for(let at=0;at<w*h;) {
      const tag=bytes[p++], repeated=tag&128, fill=repeated?bytes[p++]:0;
      let remaining=1+(tag&127);
      while(remaining) {
        const color=repeated?fill:bytes[p++], x=at%w, span=repeated?Math.min(remaining,w-x):1;
        if(color)runs.push([x,Math.floor(at/w),span,color]);
        at+=span;remaining-=span;
      }
    }
    return runs;
  });
  const track=view.getUint16(6+6*colors+2*count,true),frames=view.getUint16(track,true);
  const skyFrames=48,skyHeader=27;
  const skies=Array.from({length:7},(_,i)=>{
    const at=track+2+8*frames+i*(skyHeader+3*skyFrames);
    const bands=Array.from({length:8},(_,j)=>'#'+Array.from(bytes.subarray(at+j*3,at+j*3+3),v=>v.toString(16).padStart(2,'0')).join(''));
    return {at,bands};
  });
  return {draw(ctx,stop,tick,motion) {
    const day=stop.daylight===1, night=stop.daylight===0;
    const rect=(x,y,w,h,color)=>{ctx.fillStyle=color;ctx.fillRect(x,y,w,h);};
    const sprite=(id,left,top)=>{
      for(const [x,y,span,color] of sprites[id]) {
        const start=Math.max(0,left+x),end=Math.min(64,left+x+span),row=top+y;
        if(start<end && row>=0 && row<32)rect(start,row,end-start,1,palettes[+day][color]);
      }
    };
    const code=stop.weather??-1;
    const covered=code>=3,fog=code===45||code===48,snow=(code>=71&&code<=77)||code===85||code===86;
    const storm=code>=95,rain=code>=51&&!snow&&!storm;
    const elapsed=motion?tick:0,beat=Math.floor(elapsed/(motion===2?175:300));
    const step=Math.floor(elapsed/(motion===2?700:1200));
    const phase=stop.phase??6,{at,bands}=skies[phase];
    const design=designs[(stop.design||0)-1];
    const bandOffset=(design?phase*8:0)+(covered?4:0);
    for(let i=0;i<4;++i)rect(0,3*i,64,i===3?23:3,(design?design.bands:bands)[bandOffset+i]);
    if(!covered && code>=0 && bytes[at+24])sprite(bytes[at+24],bytes[at+25],bytes[at+26]);
    if(phase===0 || phase===5){
      const faint=covered?'#656e87':'#8798b7',bright=covered?'#a4acbd':'#ffe1a9';
      const stars=phase===0?12:3;
      for(let i=0;i<stars;++i)rect((8+i*19)%64,i*5%8,1,1,(Math.floor(beat/2)+i*3)%9<3?bright:faint);
      const comet=beat%104;
      if(stars===12 && motion && comet>=75 && comet<85){
        const x=42+2*(comet-75),y=1+Math.floor((comet-75)/3);
        rect(x-2,y-1,2,1,faint);rect(x,y,1,1,bright);
      }
    }
    if(code>0) {
      const drift=Math.floor(step/4)%80;
      for(let i=0;i<(covered?4:2);++i)sprite(1,(i*21+drift+6)%80-13,1+(i%2)*3);
    }
    const cue=at+skyHeader+3*(Math.floor(beat/2)%skyFrames);
    if(code<=3 && bytes[cue])sprite(bytes[cue],bytes[cue+1]-16,bytes[cue+2]);
    if(fog)for(let i=0;i<3;++i)rect(40+(Math.floor(step/3)+i*5)%9,6+i*4,15,1,day?'#d6dcda':'#737f91');
    if(rain||snow||storm)for(let i=0;i<14;++i) {
      const y=(i*7+step)%24,x=(i*19+(snow?Math.floor(step/2):Math.floor(y/3)))%64;
      rect(x,y,1,snow?1:2,snow?'#e9eee7':day?'#7396aa':'#6c85a3');
    }
    if(storm && step%14<2) {
      rect(59,5,2,2,'#e5cea6');rect(58,7,2,2,'#e5cea6');rect(57,9,2,1,'#e5cea6');
    }
    if(design)design.draw(rect,day,beat);
    else sprite(0,0,0);
    if(!design && snow){rect(4,4,21,1,'#e1e8df');rect(40,8,12,1,'#e1e8df');}
    if(rain||storm){rect(8+Math.floor(step/3)%2,28,6,1,day?'#abc6c9':'#577080');rect(44,29,9,1,day?'#bacdd0':'#667487');}
    const p=track+2+8*(beat%frames);
    sprite(bytes[p],bytes[p+1],bytes[p+2]);sprite(bytes[p+3],bytes[p+4],bytes[p+5]);
    const x=bytes[p+6],y=bytes[p+7];
    if(night){rect(x-1,y,1,1,'#83904e');rect(x,y,1,1,beat%4?'#f4d076':'#ffedb2');}
    else{rect(x,y,1,1,'#824756');rect(x-1,y-beat%2,1,1,'#e99062');rect(x+1,y-beat%2,1,1,'#ffca83');}
    const first=stop.seconds??-1,second=stop.corol?.seconds??-1;
    const corol=second>=0 && (first<0 || second<first || (second===first && stop.corol.atStop && !stop.atStop));
    const next=corol?stop.corol:stop,seconds=next.seconds??-1;
    if(seconds>=0 && seconds<=1200) {
      const front=4+Math.floor((1200-seconds)*54/1200),far=seconds>600,mid=seconds>150;
      sprite((far?4:mid?5:next.atStop?7:6)+(corol?4:0),front+1-(far?11:mid?19:31),far||mid?21:20);
    }
  }};
}
