#pragma once
#include "StandbyArt.h"
#include "DisplayData.h"
#include <cstdio>
#include <cstring>

namespace Standby {
enum class Stage { card, code, wifi, check, prepare, download, verify, done, retry };

inline const Display::Glyph& character(char c){
  static constexpr Display::Glyph percent={'%',3,{5,1,2,4,5}};
  if(c=='%')return percent;
  for(const auto& g:Display::font)if(g.code==static_cast<unsigned char>(c))return g;
  return Display::font[0];
}

// Coordinates always refer to the upright 64 by 32 card. The panel driver applies rotation.
template<class Pixel> void render(Pixel pixel, Stage stage, unsigned progress=0, const char* code=nullptr){
  for(int y=0;y<32;++y)for(int x=0;x<64;++x){
    const uint8_t pair=cardPixels[32*y+x/2];
    pixel(x,y,(x&1)?pair&15:pair>>4);
  }
  if(stage==Stage::card)return;
  char number[6];
  const char* label="";
  const bool meter=stage==Stage::download || stage==Stage::prepare;
  if(progress>100)progress=100;
  switch(stage){
    case Stage::code: label=code?code:"CODE";break;
    case Stage::wifi: label="WI-FI";break;
    case Stage::check: label="GITHUB";break;
    case Stage::prepare:
    case Stage::download: snprintf(number,sizeof(number),"%u%%",progress);label=number;break;
    case Stage::verify: label="VERIF";break;
    case Stage::done: label="OK";break;
    case Stage::retry: label="REESSAI";break;
    case Stage::card: return;
  }
  for(int y=21;y<=29;++y)for(int x=15;x<=48;++x)pixel(x,y,0);
  int width=-1;
  for(const char* c=label;*c;++c)width+=character(*c).width+1;
  int left=(64-width)/2;
  for(const char* c=label;*c;++c){
    const auto& g=character(*c);
    for(int y=0;y<5;++y)for(int x=0;x<g.width;++x)
      if(g.rows[y] & (1<<(g.width-1-x)))pixel(left+x,22+y,6);
    left+=g.width+1;
  }
  if(meter)for(unsigned i=0;i<30;++i)pixel(17+i,28,i<30*progress/100?6:1);
}
}
