#pragma once
#include "bus_routes.h"
#include "LiveData.h"
#include "StopScene.h"
#include <ctime>
#include <algorithm>

namespace Acacias {
extern const char* const rootCA;
struct Forecast {
  int code = -1;
  uint32_t observed = 0, sunrise[2] = {}, sunset[2] = {};
};

inline bool forecast(JsonVariantConst root, Forecast& out) {
  LiveData::Weather weather;
  Forecast next;
  if (!LiveData::weather(root, weather)) return false;
  next.code = weather.code;
  next.observed = root["current"]["time"] | 0U;
  if (next.observed < 1600000000U) return false;
  for (int i=0; i<2; ++i) {
    next.sunrise[i] = root["daily"]["sunrise"][i] | 0U;
    next.sunset[i] = root["daily"]["sunset"][i] | 0U;
    if (!next.sunrise[i] || next.sunrise[i] >= next.sunset[i]) return false;
  }
  if (next.sunset[0] >= next.sunrise[1]) return false;
  out = next;
  return true;
}

struct Report {
  stan::Departures buses;
  uint32_t sampleMs = 0;
  time_t sampleEpoch = 0;
};

inline int localSeconds(const tm& t){return t.tm_hour*3600+t.tm_min*60+t.tm_sec;}
inline bool sameDate(const tm& a,const tm& b){return a.tm_year==b.tm_year && a.tm_yday==b.tm_yday;}
inline SunHours sunHours(const Forecast& sky,const tm& today) {
  SunHours out;
  for(int i=0;i<2;++i) {
    const time_t rise=sky.sunrise[i],set=sky.sunset[i];tm dawn,dusk;
    if(rise && set && localtime_r(&rise,&dawn) && sameDate(today,dawn) && localtime_r(&set,&dusk)){
      out.rise=localSeconds(dawn);out.set=localSeconds(dusk);break;
    }
  }
  return out;
}
inline View streetWeather(const Forecast& sky, time_t epoch) {
  View out;
  tm local;
  if (epoch > 1600000000 && localtime_r(&epoch,&local)) {
    out.sun=sunHours(sky,local);out.lightAt(localSeconds(local));
    const int64_t age = int64_t(epoch) - sky.observed;
    if (sky.observed && age >= -300 && age < 3600) out.weather = sky.code;
  }
  return out;
}

// Compare Paris calendar dates. An imminent late service can still cross midnight.
inline bool nightBreak(time_t now,time_t arrival) {
  if(now<=1600000000 || arrival-now<=farSeconds)return false;
  tm here,there;
  if(!localtime_r(&now,&here) || !localtime_r(&arrival,&there))return false;
  return !sameDate(here,there) || (here.tm_hour<5 && there.tm_hour>=5);
}
// Remember the first morning bus through midnight and restarts. Use this only for
// presentation; the Stan reports keep their ETA and normal refresh cadence.
inline Departure forBoard(Departure bus,time_t now,time_t opening) {
  if(bus.seconds<=farSeconds)return bus;
  const time_t arrival=now+bus.seconds;
  if(nightBreak(now,arrival) || (now<opening && arrival>=opening-farSeconds && arrival<=opening+farSeconds)) {
    bus={};bus.service=Service::Overnight;
  }
  return bus;
}

// Monotonic time advances each stop's countdown even if a refresh is delayed.
inline Departure nextDeparture(const Report& report, uint32_t nowMs, time_t epoch) {
  Departure out;
  const auto& bus=report.buses;
  const time_t sampleEpoch=report.sampleEpoch;
  if (!sampleEpoch) return out;
  const uint32_t age = (nowMs - report.sampleMs) / 1000;
  const bool far = bus.count && bus.passages[0].minutes >= 20;
  const unsigned expiry=far ? 900U : 180U;
  if (age>=expiry || (sampleEpoch>0 && int64_t(epoch)-sampleEpoch>=expiry)) return out;
  if (bus.noService && !bus.count) out.service = Service::NoService;
  for (size_t i=0; i<bus.count; ++i) {
    const auto& p = bus.passages[i];
    // Stan floors its theoretical wait to whole minutes. A scheduled departure is on
    // a minute boundary (21:02:28 + "9h02" is the 06:05 service the following day).
    const bool scheduled=p.source==stan::Source::Theoretical && !p.atStop && sampleEpoch>0;
    const int toMinute=scheduled ? (60-sampleEpoch%60)%60 : 0;
    const int remaining = int(p.minutes)*60 + toMinute - int(age);
    // A zero-minute announcement lasts briefly. A timed prediction never opens the doors.
    if (remaining < 0 && (scheduled || p.minutes != 0 || age >= 35)) continue;
    out.seconds = std::max(remaining, 0);
    out.atStop = p.atStop;
    out.service = p.source==stan::Source::Theoretical ? Service::Timetable :
                  p.source==stan::Source::Realtime ? Service::Realtime : Service::Announced;
    if (epoch > 1600000000) {
      const time_t departure = sampleEpoch>0 ? sampleEpoch+int(p.minutes)*60+toMinute : epoch+out.seconds;
      tm local;
      if (localtime_r(&departure, &local)) out.departureMinute = local.tm_hour*60 + local.tm_min;
    }
    break;
  }
  return out;
}

bool fetchDepartures(bus::Route route, Report& out, char* error, size_t capacity);
}
