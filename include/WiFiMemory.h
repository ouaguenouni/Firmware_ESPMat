#pragma once

// Call before WiFi.mode() on a maintenance boot, when Bluetooth is idle.
void useFirmwareDownloadBuffers();
