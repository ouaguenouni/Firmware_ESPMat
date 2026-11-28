#pragma once
#include <WebServer.h>
#include <Preferences.h>

// Bluetooth Classic A2DP source, shared by the remote and the saved phone relay.
void registerSpeakerRoutes(WebServer& server, Preferences& settings);
void prepareSpeakerMemory();
void updateBluetoothSpeaker();
class MatrixPanel_I2S_DMA;
bool drawSpeakerSpectrum(MatrixPanel_I2S_DMA& matrix, bool displayAvailable);
bool speakerUsesRadio();
void hideSpeakerSpectrum();
void handleSpeakerSerial(char command);
