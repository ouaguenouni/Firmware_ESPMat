#pragma once
#include "DisplayData.h"
#include "NightBus.h"
#include "StopScene.h"
#include <string>
#include <cstdio>
#include <cstring>
#include <algorithm>
namespace Display {
struct Model {
  int palette = 0, motion = 1;
  uint32_t tick = 0;
  int hour = -1, minute = 0;
  Acacias::View stop;
};
template<size_t N> inline const Glyph& glyph(unsigned code, const Glyph (&alphabet)[N]) {
  for (const auto& g : alphabet) if (g.code == code) return g;
  for (const auto& g : alphabet) if (g.code == '?') return g;
  return alphabet[0];
}
inline const Glyph& glyph(unsigned code) { return glyph(code, font); }
// Pixel labels use ASCII, transliterating common Latin accents from UTF-8.
inline std::string label(const std::string& input) {
  std::string out;
  for (size_t i = 0; i < input.size(); ++i) {
    unsigned char c = input[i];
    if (c < 128) { out += char(c >= 'a' && c <= 'z' ? c - 32 : c); continue; }
    unsigned cp = 0; unsigned count = 0;
    if ((c & 0xe0) == 0xc0) { cp=c&31; count=1; }
    else if ((c&0xf0)==0xe0) {cp=c&15;count=2;}
    else if ((c&0xf8)==0xf0) {cp=c&7;count=3;}
    for (unsigned j=0;j<count && i+1<input.size();++j) cp=(cp<<6)|(input[++i]&63);
    if (cp>=0xe0 && cp<=0xfe) cp-=32;
    if (cp>=0xc0 && cp<=0xc5) out+='A';
    else if(cp==0xc7) out+='C';
    else if(cp>=0xc8 && cp<=0xcb) out+='E';
    else if(cp>=0xcc && cp<=0xcf) out+='I';
    else if(cp==0xd1) out+='N';
    else if(cp>=0xd2 && cp<=0xd6) out+='O';
    else if(cp>=0xd9 && cp<=0xdc) out+='U';
    else if(cp==0xdd) out+='Y';
    else out+='?';
  }
  return out;
}
template<size_t N> inline int width(const std::string& text, const Glyph (&alphabet)[N], int scale=1) {
  int w=0; for (unsigned char c : text) w+=(glyph(c, alphabet).width+1)*scale;
  return text.empty()?0:w-scale;
}
inline int width(const std::string& text, int scale=1) { return width(text, font, scale); }
template<class Canvas> class Painter {
  Canvas& c;
public:
  explicit Painter(Canvas& canvas):c(canvas){}
  void rect(int x,int y,int w,int h,uint32_t colour) { c.rect(x,y,w,h,colour); }
  void text(const std::string& t,int x,int y,int scale,uint32_t colour) {
    for (unsigned char ch : t) {
      const auto& g=glyph(ch);
      for(int row=0;row<5;++row) for(int col=0;col<g.width;++col)
        if(g.rows[row] & (1<<(g.width-1-col))) rect(x+col*scale,y+row*scale,scale,scale,colour);
      x+=(g.width+1)*scale;
    }
  }
  void departureRow(const Acacias::Departure& bus,int y,uint32_t ink) {
    char value[12]="--";
    if(bus.seconds>=0)snprintf(value,sizeof(value),"%u",(unsigned(bus.seconds)+59)/60);
    text(value,39+(15-width(value))/2,y,1,ink);
    if(bus.service==Acacias::Service::Timetable)rect(39,y+5,1,1,0xffbf68);
    if(bus.service==Acacias::Service::Realtime)rect(39,y+5,1,1,0x6ee6b1);
  }
  void shelterClock(const char* time,uint32_t ink,bool pulse) {
    // 5 x 7 numerals and a one-pixel colon fit the shelter's 25-pixel clock.
    const int dx[]={0,2,3},dy[]={0,1,3,4,6};
    int x=3;
    for(const char* p=time;*p;++p){
      const bool colon=*p==':';const auto& g=glyph(*p);
      for(int row=0;row<5;++row)for(int col=0;col<g.width;++col){
        if(g.rows[row] & (1<<(g.width-1-col)))
          rect(x+dx[col],9+dy[row],colon || col==1?1:2,row%2?2:1,colon && pulse?0x344850:ink);
      }
      x+=colon?2:6;
    }
  }
  // Off-device preview of the station collection, also used by the artwork tests.
  int render(const Model& m, const NightBus::Scene* street) {
    rect(0, 0, 64, 32, palettes[m.palette][0]);
    char time[8]="--:--";
    if(m.hour>=0)snprintf(time,sizeof(time),"%02d:%02d",m.hour,m.minute);
    const int phase=street ? street->draw(c,m.stop,m.tick,m.motion) : -1;
    // Both displays are embedded in the shelter structure and are always the top layer.
    const bool pulse=m.hour>=0 && m.motion && m.tick%1000>=500;
    const uint32_t ink=m.palette==0?0xffedd1:palettes[m.palette][1];
    shelterClock(time,pulse?ink-((ink&0xfcfcfc)>>2):ink,pulse);
    departureRow(m.stop.line11,9,0xffcf79);
    departureRow(m.stop.corol,15,0xb3efdc);
    if(m.stop.simulated) {
      rect(1,0,13,6,0x422d45);text("SIM",2,0,1,0xffc5df);
    }
    return phase;
  }
};
}
