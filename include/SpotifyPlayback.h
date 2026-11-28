#pragma once
#include <ArduinoJson.h>
#include <cstdint>
#include <cstring>

namespace SpotifyPlayback {
enum class Kind { Invalid, Idle, Track };
inline Kind classify(int http,JsonVariantConst root){
  if(http==204)return Kind::Idle;
  if(http!=200 || !root["is_playing"].is<bool>())return Kind::Invalid;
  if(!root["is_playing"].as<bool>() || strcmp(root["currently_playing_type"]|"","track") ||
     strcmp(root["item"]["type"]|"","track") || !(root["item"]["name"]|"")[0])return Kind::Idle;
  return Kind::Track;
}
inline bool fresh(bool active,uint32_t now,uint32_t sample,uint32_t progress,uint32_t duration){
  const uint32_t age=now-sample;
  return active && age<30000 && (!duration || uint64_t(progress)+age<uint64_t(duration)+8000);
}
}
