#pragma once
#include <WebServer.h>

void registerFirmwareUpdate(WebServer& server);
const char* firmwarePairingCode();
