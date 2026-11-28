#pragma once
#include <Preferences.h>
#include <WebServer.h>
namespace Retro { struct Frame; }
namespace RemoteMessages {
void begin(WebServer& server,Preferences& settings);
const char* pairingCode();
const char* fingerprint();
bool prepare(uint32_t now);
void fetch();
void finish(uint32_t now);
void noWorker(uint32_t now);
bool render(Retro::Frame& frame,uint32_t now);
}
