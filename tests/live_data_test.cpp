#include "LiveData.h"
#include "LiveState.h"
#include <cassert>
#include <cstdlib>
#include <ctime>
#include <iostream>
int main(){
  setenv("TZ",LiveState::parisTimezone,1);
  tzset();
  auto checkTime=[](time_t utc,int hour,int minute,bool summer){
    tm local{};
    assert(localtime_r(&utc,&local));
    assert(local.tm_hour==hour && local.tm_min==minute && (local.tm_isdst>0)==summer);
  };
  // Last Sundays of March and October 2026, immediately around 01:00 UTC.
  checkTime(1774745999,1,59,false);checkTime(1774746000,3,0,true);
  checkTime(1792889999,2,59,true);checkTime(1792890000,2,0,false);
  DynamicJsonDocument doc(16384);
  auto parse=[&](const char* text){assert(!deserializeJson(doc,text));return doc.as<JsonVariantConst>();};
  LiveData::Weather w;
  assert(LiveData::weather(parse(R"({"current_units":{"temperature_2m":"°C","weather_code":"wmo code"},"current":{"temperature_2m":18.6,"weather_code":3}})"),w));
  assert(w.temperature>18 && w.code==3);
  assert(LiveData::weather(parse(R"({"current":{"temperature_2m":0,"weather_code":0}})"),w));assert(w.temperature==0);
  assert(LiveData::weather(parse(R"({"current":{"temperature_2m":-12.5,"weather_code":71}})"),w));
  assert(!LiveData::weather(parse(R"({"current":{"temperature_2m":"°C","weather_code":0}})"),w));
  assert(!LiveData::weather(parse(R"({"current":{"temperature_2m":null,"weather_code":0}})"),w));
  assert(!LiveData::weather(parse(R"({"current":{"temperature_2m":1,"weather_code":4}})"),w));
  assert(!LiveData::weather(parse(R"({"current":{"temperature_2m":1}})"),w));
  std::cout << "Paris time changes and weather parsing passed.\n";
}
