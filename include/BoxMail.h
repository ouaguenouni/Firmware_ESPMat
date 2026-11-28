#pragma once
#include "MessagePairing.h"
#include <Preferences.h>
#include <WebServer.h>
namespace Retro { struct Frame; }
namespace BoxMail {
void begin(WebServer&,Preferences&,MessagePairing::Registry&,bool (*)());
void changed();
bool prepare(uint32_t);
void fetch();
void finish(uint32_t);
void noWorker(uint32_t);
bool render(Retro::Frame&,uint32_t);
}
