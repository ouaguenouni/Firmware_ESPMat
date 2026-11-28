#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <string>

namespace SpotifyDisplay {
void begin(Preferences&);
String authorize(const String& client);
bool complete(const String& state,const String& code);
bool forget();
// The live services scheduler owns the only TLS worker on this small board.
bool prepare(uint32_t now);
void fetch();
void finish(uint32_t now);
void noWorker(uint32_t now);
bool playing(uint32_t now);
void status(JsonObject out,uint32_t now);
const std::string& title();
const std::string& artist();
uint32_t trackAge(uint32_t now);
uint32_t position(uint32_t now);
uint32_t duration();
}
