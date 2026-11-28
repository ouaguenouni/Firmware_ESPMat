#include "StopData.h"
#include "StreetSimulation.h"
#include "LiveState.h"
#include <cassert>
#include <iostream>
using namespace Acacias;

int main(){
  setenv("TZ",LiveState::parisTimezone,1);tzset();
  Report report;auto& bus=report.buses;
  stan::Passage p;p.minutes=1;p.source=stan::Source::Realtime;bus.add(p);
  p.minutes=5;p.source=stan::Source::Theoretical;bus.add(p);
  const uint32_t start=UINT32_MAX-5000;
  const uint32_t night=1795376700;
  Forecast sky;sky.observed=night;sky.code=3;
  sky.sunrise[0]=1795330435;sky.sunset[0]=1795362498;
  sky.sunrise[1]=1795416922;sky.sunset[1]=1795448845;
  report.sampleEpoch=night;report.sampleMs=start;
  auto get=[&](unsigned seconds){return nextDeparture(report,start+1000U*seconds,night+seconds);};
  assert(get(0).seconds==60 && get(0).service==Service::Realtime && streetWeather(sky,night).weather==3 && streetWeather(sky,night).daylight==0);
  assert(get(59).seconds==1 && !get(60).atStop);
  assert(get(61).seconds==239 && get(61).service==Service::Timetable);
  assert(get(180).service==Service::Unknown);
  bus={};p.minutes=0;p.atStop=true;p.source=stan::Source::Realtime;bus.add(p);
  assert(get(25).atStop && !get(35).atStop && get(35).seconds==-1);
  bus={};p.minutes=554;p.atStop=false;p.source=stan::Source::Theoretical;bus.add(p);
  assert(get(240).seconds==550*60 && get(240).departureMinute==get(0).departureMinute);
  assert(get(900).seconds==-1);
  const time_t sample=1795377748; // 2026-11-22 21:02:28 in Nancy; Stan reports 9h02 to 06:05.
  bus={};p.minutes=542;bus.add(p);
  report.sampleMs=0;report.sampleEpoch=sample;
  const auto morning=nextDeparture(report,0,sample);
  assert(morning.departureMinute==365 && morning.seconds==542*60+32);
  const time_t opening=sample+morning.seconds;
  assert(nightBreak(sample,opening) && forBoard(morning,sample,0).service==Service::Overnight);
  Departure later;later.seconds=2*3600;later.service=Service::Timetable;
  assert(forBoard(later,sample-8*3600,0).seconds==7200); // long daytime gap
  const time_t beforeOpening=opening-90*60;
  later.seconds=90*60;assert(forBoard(later,beforeOpening,opening).seconds==-1);
  later.seconds=20*60;assert(forBoard(later,opening-1200,opening).seconds==1200);
  later.seconds=-1;later.service=Service::Unknown;assert(forBoard(later,sample,opening).service==Service::Unknown);
  const auto epoch=[](int year,int month,int day,int hour,int minute){
    tm t={};t.tm_year=year-1900;t.tm_mon=month-1;t.tm_mday=day;t.tm_hour=hour;t.tm_min=minute;t.tm_isdst=-1;return mktime(&t);
  };
  for(auto evening:{epoch(2026,3,28,22,0),epoch(2026,10,24,22,0),epoch(2026,12,31,22,0)}){
    assert(nightBreak(evening,evening+8*3600));
    assert(!nightBreak(evening+115*60,evening+125*60)); // last bus at 00:05
  }
  assert(nextDeparture(report,3000,sample+3).seconds==morning.seconds-3);
  Report corol;
  assert(nextDeparture(corol,0,sample).service==Service::Unknown);
  corol.sampleEpoch=sample;corol.sampleMs=0;p.source=stan::Source::Realtime;p.minutes=3;corol.buses.add(p);
  View both;both.line11=morning;both.corol=nextDeparture(corol,0,sample);
  assert(both.corolIsCloser() && both.corol.seconds==180 && both.line11.departureMinute==365);
  both.corol=nextDeparture(corol,181000,sample+181);both.line11=nextDeparture(report,181000,sample+181);
  assert(!both.corolIsCloser() && both.corol.seconds==-1 && both.line11.departureMinute==365);
  report.sampleMs=start;report.sampleEpoch=night;
  bus={};bus.noService=true;assert(get(0).service==Service::NoService);
  assert(streetWeather(sky,sky.sunset[0]).daylight==0);
  assert(streetWeather(sky,sky.sunrise[1]).daylight==1);
  assert(streetWeather(sky,sky.sunset[1]-1).daylight==1);
  assert(streetWeather(sky,sky.sunset[1]).daylight==0);
  assert(streetWeather(sky,sky.sunrise[1]).weather==-1);
  assert(streetWeather(sky,0).daylight==-1);
  const char* feed=R"({"current":{"time":1795376700,"weather_code":3,"temperature_2m":4.5},"daily":{"sunrise":[1795330435,1795416922],"sunset":[1795362498,1795448845]}})";
  DynamicJsonDocument doc(2048);assert(!deserializeJson(doc,feed));
  Forecast parsed;assert(forecast(doc.as<JsonVariantConst>(),parsed) && parsed.code==3);
  doc["daily"]["sunset"][1]=nullptr;
  assert(!forecast(doc.as<JsonVariantConst>(),parsed) && parsed.sunset[1]==1795448845);
  Simulation sim;
  assert(designIndex("0")==0 && designIndex("7")==7 && designIndex("")==-1 && designIndex("8")==-1 && designIndex("01")==-1);
  View decorated;decorated.design=6;
  assert(sim.start("15:00","2","3",0,"0","5"));sim.apply(decorated,10);assert(decorated.design==5);
  assert(!sim.start("15:00","2","3",0,"0","8") && sim.design==5);
  assert(sim.start("15:00","2","3",0));decorated.design=6;sim.apply(decorated,10);assert(decorated.design==6);
  sim.stop();
  assert(!sim.active() && sim.start("23:59","1","0",UINT32_MAX-10));
  assert(sim.clockSeconds(59)==86399 && sim.clockSeconds(60)==0);
  const uint32_t afterWrap=49;
  assert(sim.clockSeconds(afterWrap-sim.startedAt)==0);
  for(const char* invalid:{"24:00","12:60","9:00","11-28","10:x0",""}){
    assert(!sim.start(invalid,"1","2",1));
  }
  for(const char* invalid:{"-1","4321","","1.5","2m","+1","12345"}){
    assert(!sim.start("10:00",invalid,"2",1) && !sim.start("10:00","0",invalid,3));
  }
  assert(sim.startMinute==1439 && sim.line11Minutes==1 && sim.corolMinutes==0 && sim.startedAt==UINT32_MAX-10);
  View demo=streetWeather(sky,night);sim.apply(demo,0);
  assert(demo.simulated && demo.daylight==0 && demo.weather==sky.code && demo.corolIsCloser());
  assert(demo.line11.seconds==60 && demo.corol.atStop && demo.corol.seconds==0 && demo.corol.service==Service::Simulated);
  sim.apply(demo,29);assert(demo.corol.atStop && demo.line11.seconds==31);
  sim.apply(demo,30);assert(demo.corol.seconds==-1 && !demo.corol.atStop);
  sim.apply(demo,60);assert(demo.line11.seconds==0 && demo.line11.atStop);
  sim.apply(demo,90);assert(demo.line11.seconds==-1 && !demo.line11.atStop);
  assert(sim.start("00:00","4320","120",100) && sim.clockSeconds(86401)==1);
  assert(sim.departure(sim.line11Minutes,0).service==Service::Overnight);
  assert(sim.departure(4320,259200-1200).seconds==1200);
  assert(sim.start("22:45","480","4",0,"73"));sim.apply(demo,0);
  assert(demo.weather==73 && demo.phase==Light::Night && demo.line11.service==Service::Overnight && demo.corol.seconds==240);
  assert(!sim.start("12:00","2","1",7,"44") && !sim.start("12:00","2","1",7,"rain") && sim.weather==73 && sim.startMinute==1365);
  for(const char* allowed:{"0","2","3","45","61","73","95"})assert(sim.start("12:00","4","9",0,allowed));
  assert(sim.start("12:00","4","9",0,"live"));demo=streetWeather(sky,night);sim.apply(demo,0);
  assert(demo.weather==sky.code && sim.weather==-1);
  for(int day=0;day<2;++day){
    demo=streetWeather(sky,sky.sunrise[day]);const int rise=demo.sun.rise,set=demo.sun.set,mid=(rise+set)/2;
    assert(demo.phase==Light::Dawn && demo.daylight);
    assert(demo.sun.phase(rise-2701)==Light::Night && demo.sun.phase(rise-2700)==Light::Dawn);
    assert(demo.sun.phase(rise+2700)==Light::Morning && demo.sun.phase(mid)==Light::Noon);
    assert(demo.sun.phase(mid+1800)==Light::Afternoon && demo.sun.phase(set-2700)==Light::Dusk);
    assert(demo.sun.phase(set+2700)==Light::Night);
    assert(streetWeather(sky,sky.sunset[day]).phase==Light::Dusk);
  }
  assert(streetWeather({},night).sun.rise==7*3600 && streetWeather(sky,sky.sunset[1]+86400).sun.set==19*3600);
  assert(streetWeather({},0).phase==Light::Unknown);
  assert(!streetWeather(sky,night).simulated && nextDeparture(corol,0,sample).seconds==180);
  sim.stop();assert(!sim.active());
  stan::Row r;strcpy(r.line,"11");strcpy(r.direction,"Heillecourt");assert(!bus::follows(r,bus::Route::Line11));
  strcpy(r.direction,"Saulxures Jardins Fleuris");assert(bus::follows(r,bus::Route::Line11));
  strcpy(r.direction,"Tomblaine Maria Deraismes");assert(bus::follows(r,bus::Route::Line11));
  strcpy(r.line,"Corol");strcpy(r.direction,"C1 - Nancy - Jarville");assert(bus::follows(r,bus::Route::CorolC1));
  strcpy(r.direction,"C2 - Vélodrome");assert(!bus::follows(r,bus::Route::CorolC1));
  std::cout<<"Stop reports, isolated scene clock, simulated arrivals, midnight rollover and solar transitions passed.\n";
}
