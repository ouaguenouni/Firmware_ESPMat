// The independent ota_1 image downloads the radio while its own flash stays intact.
#include <Arduino.h>
#include <WebServer.h>
#include "UpdateMaintenance.h"
namespace { WebServer server(80); }
void setup(){Serial.begin(115200);UpdateMaintenance::begin(server);}
void loop(){UpdateMaintenance::tick();}
