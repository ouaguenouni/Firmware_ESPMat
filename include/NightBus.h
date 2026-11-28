#pragma once
#include "StopScene.h"
#include <algorithm>
#include <cstdint>

namespace NightBus {
extern const uint8_t data[] asm("_binary_media_dernier11_bin_start");
extern const uint8_t end[] asm("_binary_media_dernier11_bin_end");
extern const uint8_t designs[] asm("_binary_media_street_designs_bin_start");
extern const uint8_t designsEnd[] asm("_binary_media_street_designs_bin_end");
constexpr unsigned clockLayout = 2;
enum Sprite { Station, Cloud, Sun, Moon, DistantBus, MidBus, Bus, Doors, DistantCorol };
enum Weather { Unavailable, Clear, Fair, Overcast, Fog, Rain, Snow, Storm };
inline Weather weatherFor(int code) {
  if(code<0)return Unavailable;
  if(code==0)return Clear;
  if(code<=2)return Fair;
  if(code==3)return Overcast;
  if(code==45 || code==48)return Fog;
  if((code>=71 && code<=77) || code==85 || code==86)return Snow;
  if(code>=95)return Storm;
  return Rain;
}
// The front of the bus follows the announced waiting time along the road.
inline int busFront(int seconds) {
  return seconds<0 || seconds>Acacias::farSeconds ? -1 :
         4 + (Acacias::farSeconds-seconds)*54/Acacias::farSeconds;
}
struct Scene {
  const uint8_t* bytes;
  const uint8_t* collection;
  Scene(const uint8_t* atlas,const uint8_t* alternatives=nullptr):bytes(atlas),collection(alternatives){}
  static unsigned word(const uint8_t* p) { return p[0] | (unsigned(p[1])<<8); }
  static uint32_t rgb(const uint8_t* p){return uint32_t(p[0])<<16 | uint32_t(p[1])<<8 | p[2];}
  template<class Canvas> void drawStation(Canvas& c,const uint8_t* design,bool day,unsigned beat) const {
    const uint8_t* palette=design+(day?48:0);
    const uint8_t* p=design+96+7*24;
    for(int y=0;y<32;++y){
      for(int x=0;x<64;){
        const uint8_t run=*p++;const int width=(run>>4)+1,color=run&15;
        if(color)c.rect(x,y,width,1,rgb(palette+3*color));
        x+=width;
      }
    }
    const uint8_t* frame=p+34*((beat/2)%4);
    for(int i=0;i<64;i++){
      const int pair=frame[2+i/2],color=(i%2?pair:pair>>4)&15;
      if(color)c.rect(frame[0]+i%8,frame[1]+i/8,1,1,rgb(palette+3*color));
    }
  }
  template<class Canvas> void sprite(Canvas& c, unsigned id, int left, int top, bool day) const {
    const uint8_t* palette=bytes+6+(day ? 3*bytes[4] : 0);
    const uint8_t* offsets=bytes+6+6*bytes[4];
    const uint8_t* source=bytes+word(offsets+2*id);
    const int width=*source++, height=*source++;
    int x=0,y=0;
    while(y<height) {
      const uint8_t tag=*source++;
      int remaining=1+(tag&127);
      const bool repeated=tag&128;
      const int repeatedColor=repeated ? *source++ : 0;
      while(remaining) {
        const int color=repeated ? repeatedColor : *source++;
        const int span=repeated ? std::min(remaining,width-x) : 1;
        const int x0=std::max(left+x,0), x1=std::min(left+x+span,64);
        if(color && x0<x1 && top+y>=0 && top+y<32) {
          c.rect(x0,top+y,x1-x0,1,rgb(palette+3*color));
        }
        remaining-=span;x+=span;
        if(x==width){x=0;++y;}
      }
    }
  }

  template<class Canvas> int draw(Canvas& c,const Acacias::View& stop,uint32_t tick,int motion) const {
    const bool day=stop.daylight==1, night=stop.daylight==0;
    const Weather weather=weatherFor(stop.weather);
    const bool covered=weather>=Overcast;
    const uint32_t elapsed=motion ? tick : 0;
    const unsigned beat=elapsed/(motion==2?175U:300U);
    const unsigned step=elapsed/(motion==2?700U:1200U);
    const uint8_t* offsets=bytes+6+6*bytes[4];
    const uint8_t* track=bytes+word(offsets+2*bytes[5]);
    constexpr int skyFrames=48,skyHeader=27;
    const uint8_t* sky=track+2+8*word(track)+int(stop.phase)*(skyHeader+3*skyFrames);
    const uint8_t* design=collection && stop.design>0 && stop.design<=collection[4] ?
      collection+word(collection+5+2*(stop.design-1)) : nullptr;
    const uint8_t* bands=(design?design+96+24*int(stop.phase):sky)+(covered?12:0);
    for(int i=0;i<4;++i)c.rect(0,3*i,64,i==3?23:3,rgb(bands+3*i));
    if(!covered && weather!=Unavailable && sky[24])sprite(c,sky[24],sky[25],sky[26],day);
    if(stop.phase==Acacias::Light::Night || stop.phase==Acacias::Light::Dusk) {
      // The darkest pinpricks remain in the small openings between clouds.
      const uint32_t faint=covered?0x656e87:0x8798b7;
      const uint32_t bright=covered?0xa4acbd:0xffe1a9;
      const unsigned stars=stop.phase==Acacias::Light::Night?12:3;
      for(unsigned i=0;i<stars;++i) {
        const int x=(8+i*19)%64,y=(i*5)%8;
        c.rect(x,y,1,1,(beat/2+i*3)%9<3 ? bright : faint);
      }
      const unsigned comet=beat%104;
      if(stars==12 && motion && comet>=75 && comet<85) {
        const int x=42+2*(comet-75),y=1+(comet-75)/3;
        c.rect(x-2,y-1,2,1,faint);c.rect(x,y,1,1,bright);
      }
    }
    if(weather==Fair || covered) {
      const int drift=(step/4)%80;
      for(int i=0;i<(covered?4:2);++i)sprite(c,Cloud,(i*21+drift+6)%80-13,1+(i%2)*3,day);
    }
    const uint8_t* cue=sky+skyHeader+3*((beat/2)%skyFrames);
    if(weather<=Overcast && cue[0])sprite(c,cue[0],int(cue[1])-16,cue[2],day);
    if(weather==Fog)for(int i=0;i<3;++i)c.rect(40+(step/3+i*5)%9,6+i*4,15,1,day?0xd6dcda:0x737f91);
    if(weather==Rain || weather==Snow || weather==Storm) {
      for(unsigned i=0;i<14;++i) {
        const int y=(i*7+step)%24;
        const int x=(i*19+(weather==Snow?step/2:y/3))%64;
        c.rect(x,y,1,weather==Snow?1:2,weather==Snow?0xe9eee7:day?0x7396aa:0x6c85a3);
      }
    }
    if(weather==Storm && step%14<2) {
      c.rect(59,5,2,2,0xe5cea6);c.rect(58,7,2,2,0xe5cea6);c.rect(57,9,2,1,0xe5cea6);
    }
    if(design)drawStation(c,design,day,beat);
    else sprite(c,Station,0,0,day);
    if(!design && weather==Snow) { c.rect(4,4,21,1,0xe1e8df);c.rect(40,8,12,1,0xe1e8df); }
    if(weather==Rain || weather==Storm) {
      c.rect(8+(step/3)%2,28,6,1,day?0xabc6c9:0x577080);c.rect(44,29,9,1,day?0xbacdd0:0x667487);
    }
    const unsigned frame=beat%word(track);
    const uint8_t* pose=track+2+8*frame;
    sprite(c,pose[0],pose[1],pose[2],day);
    sprite(c,pose[3],pose[4],pose[5],day);
    const int flyX=pose[6],flyY=pose[7];
    if(night) {
      c.rect(flyX-1,flyY,1,1,0x83904e);c.rect(flyX,flyY,1,1,beat%4?0xf4d076:0xffedb2);
    } else {
      c.rect(flyX,flyY,1,1,0x824756);
      c.rect(flyX-1,flyY-int(beat%2),1,1,0xe99062);c.rect(flyX+1,flyY-int(beat%2),1,1,0xffca83);
    }
    const bool corol=stop.corolIsCloser();
    const auto& next=corol?stop.corol:stop.line11;
    const int front=busFront(next.seconds);
    if(front>=0) {
      const bool far=next.seconds>600, mid=next.seconds>150;
      const unsigned vehicle=(far?DistantBus:mid?MidBus:next.atStop?Doors:Bus)+(corol?DistantCorol-DistantBus:0);
      sprite(c,vehicle,front+1-(far?11:mid?19:31),far||mid?21:20,day);
    }
    return frame;
  }
};
}
