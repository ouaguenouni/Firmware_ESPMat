#pragma once

namespace Acacias {
constexpr int farSeconds = 20 * 60;
constexpr int lastDesign=7;
inline int designIndex(const char* text) {
  return text && text[0]>='0' && text[0]<='0'+lastDesign && !text[1] ? text[0]-'0' : -1;
}
enum class Service { Unknown, NoService, Realtime, Timetable, Announced, Simulated, Overnight };
enum class Light { Night, Dawn, Morning, Noon, Afternoon, Dusk, Unknown };
struct SunHours {
  int rise=7*3600, set=19*3600;
  Light phase(int seconds) const {
    const int twilight=45*60,mid=(rise+set)/2;
    if(seconds<rise-twilight || seconds>=set+twilight)return Light::Night;
    if(seconds<rise+twilight)return Light::Dawn;
    if(seconds<mid-30*60)return Light::Morning;
    if(seconds<mid+30*60)return Light::Noon;
    return seconds<set-twilight ? Light::Afternoon : Light::Dusk;
  }
};
struct Departure {
  Service service = Service::Unknown;
  int seconds = -1, departureMinute = -1;
  bool atStop = false;
};
struct View {
  Departure line11, corol;
  bool simulated=false;
  int design=0;
  int weather = -1, daylight = -1;
  SunHours sun;
  Light phase=Light::Unknown;
  void lightAt(int seconds) {
    daylight=seconds>=sun.rise && seconds<sun.set;
    phase=sun.phase(seconds);
  }
  bool corolIsCloser() const {
    return corol.seconds>=0 && (line11.seconds<0 || corol.seconds<line11.seconds ||
      (corol.seconds==line11.seconds && corol.atStop && !line11.atStop));
  }
};
inline const char* name(Service service) {
  static const char* const names[] = {"unknown","none","realtime","timetable","announced","simulation","overnight"};
  return names[int(service)];
}
}
