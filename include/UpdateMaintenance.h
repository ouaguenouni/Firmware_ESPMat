#pragma once
#include <Preferences.h>
#include <WebServer.h>

namespace UpdateMaintenance {
// In the radio image, enter preparation only after an authorized update or retry.
bool begin(WebServer& server);
void tick();
bool themeInstalled(Preferences& settings);
void serveCard(WebServer& server);
}
