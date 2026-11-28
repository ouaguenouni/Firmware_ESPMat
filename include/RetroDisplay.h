#pragma once
#include "Display.h"

namespace Retro {
constexpr unsigned motelLayout=3, orbitLayout=4;
inline bool layout(unsigned value){return value==motelLayout || value==orbitLayout;}
inline bool busLayout(unsigned value){return value==NightBus::clockLayout || layout(value);}
inline unsigned u16(const uint8_t* p){return p[0]|(unsigned(p[1])<<8);}
inline uint32_t u32(const uint8_t* p){return u16(p)|(uint32_t(u16(p+2))<<16);}
inline unsigned state(int seconds){return seconds<0?3:seconds==0?2:seconds<60?1:0;}
inline void waitText(int seconds,char (&out)[12]){
  if(seconds<0){strcpy(out,"--:--");return;}
  const unsigned m=unsigned(seconds)/60, h=m/60;
  if(m<100)snprintf(out,sizeof(out),"%02u:%02u",m,unsigned(seconds)%60);
  else if(h<10)snprintf(out,sizeof(out),"%uH%02u",h,m%60);
  else snprintf(out,sizeof(out),"%uH+",std::min(99u,h));
}
struct Frame {
  // Also the wire representation of the preview: RGB palette followed by two LEDs per byte.
  uint8_t data[48+1024]={};
  void pixel(unsigned i,uint8_t ink){
    auto& b=data[48+i/2]; b=(i&1)?uint8_t((b&0xf0)|ink):uint8_t((b&15)|(ink<<4));
  }
  void apply(const uint8_t* patch){
    const unsigned n=u16(patch);patch+=2;
    for(unsigned i=0;i<n;++i,patch+=2){const unsigned v=u16(patch);pixel(v>>4,v&15);}
  }
  void scenery(const uint8_t* art,unsigned scene,uint32_t tick,bool motion,int c1,int eleven){
    const auto* desc=art+u32(art+4+scene*4);
    const unsigned frame=motion?(tick/u16(desc+2))%u16(desc):0;
    memcpy(data,desc+4,sizeof(data));
    const auto* slots=desc+1076+28*frame;
    apply(art+u32(slots));
    if(scene!=2){
      if(state(c1))apply(art+u32(slots+4*state(c1)));
      if(state(eleven))apply(art+u32(slots+4*(3+state(eleven))));
    }
  }
  template<size_t N>
  void text(const Display::Glyph (&alphabet)[N],const std::string& s,int x,int y,unsigned ink,int left=0,int right=64){
    for(unsigned char ch:s){
      const auto& g=Display::glyph(ch,alphabet);
      if(x>=right)break;
      for(int col=0;col<g.width;++col)if(x+col>=left && x+col<right)
        for(int row=0;row<5;++row)if(g.rows[row]&(1<<(g.width-1-col)))pixel((y+row)*64+x+col,ink);
      x+=g.width+1;
    }
  }
  void center(const char* value,int cx,int y,unsigned ink){text(Display::font,value,cx-Display::width(value)/2,y,ink);}
  void buses(const uint8_t* art,bool orbit,uint32_t tick,bool motion,const char* clock,int c1,int eleven){
    scenery(art,orbit?1:0,tick,motion,c1,eleven);
    char a[12],b[12];waitText(c1,a);waitText(eleven,b);
    center(clock,orbit?22:11,orbit?1:10,orbit?5:10);
    center(a,orbit?18:34,orbit?26:20,orbit?7:13);
    center(b,orbit?46:54,orbit?26:20,orbit?7:13);
  }
  void songLine(const std::string& s,int y,unsigned ink,uint32_t age){
    constexpr int left=36,right=63;
    const int travel=std::max(0,Display::width(s,Display::microsillonFont)-(right-left));
    // Pause on each end so both the beginning and end of long titles can be read.
    const int offset=travel?std::max(0,std::min(travel,int((age/150)%(travel+19))-9)):0;
    text(Display::microsillonFont,s,left-offset,y,ink,left,right);
  }
  void song(const uint8_t* art,uint32_t tick,bool motion,const std::string& title,const std::string& artist,
            uint32_t age,uint32_t position,uint32_t duration){
    scenery(art,2,tick,motion,-1,-1);
    char elapsed[12];waitText(int(position/1000),elapsed);
    songLine(title,6,15,age);
    text(Display::microsillonFont,elapsed,36,12,13);
    songLine(artist,21,10,age);
    const unsigned filled=duration?std::min<uint64_t>(24,uint64_t(position)*24/duration):0;
    for(unsigned x=0;x<filled;++x)pixel(28*64+37+x,6);
  }
  template<class Canvas> void draw(Canvas& c) const{
    for(int y=0;y<32;y++){
      unsigned previous=16;int start=0;
      for(int x=0;x<=64;x++){
        const unsigned i=y*64+x;
        const unsigned ink=x==64?16:(i&1?data[48+i/2]&15:data[48+i/2]>>4);
        if(ink==previous)continue;
        if(x>0){const auto* rgb=data+3*previous;c.rect(start,y,x-start,1,(uint32_t(rgb[0])<<16)|(rgb[1]<<8)|rgb[2]);}
        previous=ink;start=x;
      }
    }
  }
};
}
