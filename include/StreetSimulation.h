#pragma once
#include "StopData.h"

namespace Acacias {
// A scene clock in RAM. Network time and Stan sample ages always use the real clock.
struct Simulation {
  int startMinute=-1, line11Minutes=0, corolMinutes=0, weather=-1, design=-1;
  uint32_t startedAt=0;
  bool active() const {return startMinute>=0;}
  void stop(){startMinute=-1;}

  static int number(const char* text,int length) {
    int n=0;
    if(!length || length>4)return -1;
    for(int i=0;i<length;++i){
      if(text[i]<'0' || text[i]>'9')return -1;
      n=10*n+text[i]-'0';
    }
    return n;
  }
  bool start(const char* clock,const char* line11,const char* corol,uint32_t now,const char* conditions="",const char* scenery="") {
    if(strlen(clock)!=5 || clock[2]!=':')return false;
    const int h=number(clock,2),m=number(clock+3,2);
    const int a=number(line11,strlen(line11)),b=number(corol,strlen(corol));
    const int nextDesign=designIndex(scenery);
    if(*scenery && nextDesign<0)return false;
    if(h<0 || h>23 || m<0 || m>59 || a<0 || a>4320 || b<0 || b>4320)return false;
    int code=-1;
    if(*conditions && strcmp(conditions,"live")){
      code=number(conditions,strlen(conditions));
      if(code!=0 && code!=2 && code!=3 && code!=45 && code!=61 && code!=73 && code!=95)return false;
    }
    weather=code;design=nextDesign;
    startMinute=h*60+m;line11Minutes=a;corolMinutes=b;startedAt=now;
    return true;
  }
  int clockSeconds(uint32_t elapsed) const {return (60*startMinute+elapsed%86400U)%86400U;}
  Departure departure(int minutes,uint32_t elapsed) const {
    Departure bus;
    const uint32_t arrival=60U*minutes;
    const unsigned first=60U*startMinute+arrival;
    if(elapsed<arrival && arrival-elapsed>farSeconds && (first>=86400U || (startMinute<5*60 && first>=5*3600U))) {
      bus.service=Service::Overnight;return bus;
    }
    if(elapsed<arrival+30) {
      bus.seconds=elapsed<arrival ? int(arrival-elapsed) : 0;
      bus.atStop=elapsed>=arrival;
      bus.service=Service::Simulated;
    }
    return bus;
  }
  void apply(View& street,uint32_t elapsed) const {
    street.simulated=true;
    if(design>=0)street.design=design;
    street.lightAt(clockSeconds(elapsed));
    if(weather>=0)street.weather=weather;
    street.line11=departure(line11Minutes,elapsed);street.corol=departure(corolMinutes,elapsed);
  }
};
}
