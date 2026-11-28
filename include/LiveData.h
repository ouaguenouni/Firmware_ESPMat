#pragma once
#include <ArduinoJson.h>
#include <cmath>

namespace LiveData {
struct Weather { float temperature = 0; int code = 0; };
inline bool validCode(int c) {
  return c == 0 || c == 1 || c == 2 || c == 3 || c == 45 || c == 48 ||
    c == 51 || c == 53 || c == 55 || c == 56 || c == 57 || c == 61 || c == 63 || c == 65 ||
    c == 66 || c == 67 || c == 71 || c == 73 || c == 75 || c == 77 ||
    c == 80 || c == 81 || c == 82 || c == 85 || c == 86 || c == 95 || c == 96 || c == 99;
}
inline bool weather(JsonVariantConst root, Weather& out) {
  auto current = root["current"];
  if (!current["temperature_2m"].is<float>() || !current["weather_code"].is<int>()) return false;
  Weather candidate;
  candidate.temperature = current["temperature_2m"].as<float>();
  candidate.code = current["weather_code"].as<int>();
  if (!std::isfinite(candidate.temperature) || candidate.temperature < -100 || candidate.temperature > 70 || !validCode(candidate.code)) return false;
  out = candidate;
  return true;
}
}
