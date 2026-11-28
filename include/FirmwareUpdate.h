#pragma once
#include <WebServer.h>
class MatrixPanel_I2S_DMA;
void registerFirmwareUpdate(WebServer& server, MatrixPanel_I2S_DMA& panel);
bool drawFirmwareScreen();
