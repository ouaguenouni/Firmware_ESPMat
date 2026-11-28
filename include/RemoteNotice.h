#pragma once
#include "RetroDisplay.h"
#include <vector>

namespace RemoteMessages {
class Notice {
  std::vector<std::string> lines;
  uint32_t started=0, span=0;
  bool repeat=false;
public:
  void clear(){lines.clear();}
  void show(const char* utf8,unsigned seconds,uint32_t now,bool cycle=false){
    repeat=cycle;
    const auto text=Display::label(utf8);
    lines.clear();
    started=now;
    span=seconds*1000U;
    size_t at=0;
    while(at<text.size()){
      if(text[at]==' '){++at;continue;}
      size_t end=at,space=std::string::npos;
      int width=-1;
      while(end<text.size()){
        width+=1+Display::glyph(text[end],Display::microsillonFont).width;
        if(width>60)break;
        if(text[end]==' ')space=end;
        ++end;
      }
      if(end<text.size() && text[end]!=' ' && space!=std::string::npos)end=space;
      lines.push_back(text.substr(at,end-at));
      at=end;
    }
  }
  bool draw(Retro::Frame& frame,uint32_t now){
    const uint32_t age=now-started;
    if(lines.empty())return false;
    if(age>=span){clear();return false;}
    memset(frame.data,0,sizeof(frame.data));
    const uint8_t palette[]={27,22,25,255,232,191,246,157,69,109,69,43};
    memcpy(frame.data,palette,sizeof(palette));
    frame.text(Display::microsillonFont,"MESSAGE",2,2,2);
    for(unsigned x=2;x<62;x++)frame.pixel(8*64+x,3);
    const size_t pages=(lines.size()+2)/3;
    const size_t first=(repeat && span/pages>3500 ? (age/3500)%pages : uint64_t(age)*pages/span)*3;
    const size_t count=std::min(size_t(3),lines.size()-first);
    for(size_t i=0;i<count;i++){
      const auto& line=lines[first+i];
      const int x=(64-Display::width(line,Display::microsillonFont))/2;
      frame.text(Display::microsillonFont,line,x,19-int(count-1)*3+int(i)*6,1);
    }
    return true;
  }
};
}
