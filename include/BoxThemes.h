#pragma once
#include "RetroDisplay.h"
namespace BoxThemes {
enum Theme { motel, orbite, alpin, abribus, count };
constexpr const char* ids[]={"motel","orbite","alpin","abribus"};
template<class Canvas> void paint(Canvas& canvas,Retro::Frame& frame,Theme theme,const uint8_t* retro,
                                  const NightBus::Scene& street,const Acacias::View& stop,
                                  int hour,int minute,int second,uint32_t tick){
  char clock[8]="--:--";
  if(hour>=0)snprintf(clock,sizeof(clock),"%02d:%02d",hour,minute);
  if(theme==motel || theme==orbite){
    frame.buses(retro,theme==orbite,tick,true,clock,stop.corol.seconds,stop.line11.seconds);
    frame.draw(canvas);return;
  }
  auto scene=stop;scene.design=theme==alpin?1:0;
  street.draw(canvas,scene,tick,1);
  Display::Painter<Canvas> painter(canvas);
  painter.shelterClock(clock,0xffedd1,hour>=0 && second%2);
  painter.departureRow(stop.line11,9,0xffcf79);
  painter.departureRow(stop.corol,15,0xb3efdc);
}
}
