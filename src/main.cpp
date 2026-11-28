// Classic ESP32-WROOM + one Waveshare 64x32 HUB75 panel.
// Build and upload with PlatformIO; the browser UI is embedded from include/.
#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <Fonts/TomThumb.h>
#include <algorithm>
#include <vector>
#include <esp_system.h>
#include <lwip/sockets.h>
#include <driver/gpio.h>
#include <rom/gpio.h>
#include <soc/gpio_sig_map.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include "FrameProtocol.h"
#include "live.h"
#include "BluetoothSpeaker.h"
#include "GiftState.h"
#include "NightBus.h"
#include "web_ui.h"
#include "ControllerCheck.h"
#include "FirmwareUpdate.h"
#include "FirmwareVersion.h"
#include "SpotifyDisplay.h"
#include "RemoteMessages.h"
extern const char radioPage[] asm("_binary_web_radio_html_start");
extern const uint8_t retroArtStart[] asm("_binary_media_retro_radio_bin_start");
extern const uint8_t retroArtEnd[] asm("_binary_media_retro_radio_bin_end");

static_assert(PIXEL_COLOR_DEPTH_BITS == 6,
              "Compile the HUB75 library with the same six-bit depth as the DMA buffer.");

class PanelWebServer : public WebServer {
public:
  using WebServer::WebServer;
  bool listening() { return bool(_server); }
};
PanelWebServer server(80);
DNSServer setupDNS;
Preferences settings;
MatrixPanel_I2S_DMA* panel = nullptr;
// Uploaded pixels are copied to panel DMA only after validation. Staging in
// RTC slow RAM leaves normal byte-addressable RAM available for Wi-Fi and A2DP.
RTC_SLOW_ATTR MatrixProtocol::FrameReceiver incomingFrame;
String hostname, apName, apPassword, savedSSID, savedPassword;
bool apRunning = false, wasConnected = false, mdnsRunning = false;
bool directNotice = false;
uint32_t directNoticeAt = 0;
bool connecting = false, changeWiFiPending = false, receivedContent = false;
uint32_t connectStarted = 0, changeWiFiAt = 0, framesReceived = 0;
uint8_t brightness = 30;
// Adafruit GFX rotation 2 is a half turn, keeping the logical canvas 64 x 32.
constexpr uint8_t HALF_TURN = 2;
unsigned uploadFiles = 0;
gpio_drive_cap_t clockDrive = GPIO_DRIVE_CAP_3;
bool runtimeClockPhase = true;
constexpr uint32_t WIFI_CONNECT_TIMEOUT_MS = 20000;
bool scanInProgress = false, scanQueued = false, scanAttempted = false, scanReportToSerial = false;
bool setupScreenWasVisible = false;
uint32_t scanStartedAt = 0, setupScreenDrawnAt = 0, connectedNoticeAt = 0;
uint32_t wifiRadioChangedAt = 0;
String scanNetworksJSON = "[]", scanError;

bool wifiSetupVisible() {
  return apRunning && WiFi.status() != WL_CONNECTED;
}

void setupLine(const String& text, int16_t top, uint16_t colour) {
  int16_t x, y;
  uint16_t width, height;
  panel->getTextBounds(text, 0, 0, &x, &y, &width, &height);
  panel->setTextColor(colour);
  panel->setCursor((64 - int16_t(width)) / 2 - x, top - y);
  panel->print(text);
}

void drawWiFiScreen() {
  const bool setup = wifiSetupVisible() || directNotice;
  const bool connectedNotice = WiFi.status() == WL_CONNECTED && connectedNoticeAt &&
                               uint32_t(millis() - connectedNoticeAt) < 8000;
  if (!setup && !connectedNotice) {
    setupScreenWasVisible = false;
    return;
  }
  if (setupScreenWasVisible && uint32_t(millis() - setupScreenDrawnAt) < 1000) return;
  if (!setupScreenWasVisible) {
    Serial.println(setup ? "[SetupScreen] " + apName + " http://" + WiFi.softAPIP().toString() :
                           "[SetupScreen] Connected: http://" + WiFi.localIP().toString());
  }
  setupScreenWasVisible = true;
  setupScreenDrawnAt = millis();
  panel->fillScreen(0);
  panel->setFont(&TomThumb);
  panel->setTextSize(1);
  panel->setTextWrap(false);
  const uint16_t white = panel->color565(255, 255, 255);
  const uint16_t cyan = panel->color565(80, 220, 255);
  if (setup) {
    setupLine(connecting ? "CONNECTING..." : "JOIN THIS WI-FI", 1, cyan);
    setupLine(apName, 9, white);
    setupLine(WiFi.softAPIP().toString(), 17, cyan);
    setupLine("KEY " + apPassword, 25, white);
  } else {
    setupLine("WI-FI CONNECTED", 3, cyan);
    setupLine(WiFi.localIP().toString(), 13, white);
    setupLine("OPEN IN BROWSER", 23, cyan);
  }
  panel->flipDMABuffer();
  panel->setFont(nullptr);
}

bool wifiScreenVisible() {
  return wifiSetupVisible() || directNotice || (WiFi.status() == WL_CONNECTED && connectedNoticeAt &&
                                uint32_t(millis() - connectedNoticeAt) < 8000);
}

enum SignalDriveMode : uint8_t { SIGNALS_DEFAULT, CONTROL_SOFT, ALL_SOFT };
SignalDriveMode signalDriveMode = SIGNALS_DEFAULT;

struct TimingProfile {
  char id;
  bool phase;
  uint8_t blanking;
  gpio_drive_cap_t drive;
  uint8_t divider;
  SignalDriveMode signals;
};

// Classic ESP32, pinned HUB75 library: 80 MHz / (divider * 2).
// Divider 4 is its normal 10 MHz output; divider 8 gives a 5 MHz trial.
const TimingProfile timingProfiles[] = {
  {'A', false, 4, GPIO_DRIVE_CAP_2, 4, SIGNALS_DEFAULT},
  {'B', false, 4, GPIO_DRIVE_CAP_2, 8, SIGNALS_DEFAULT},
  {'C', true,  4, GPIO_DRIVE_CAP_2, 4, SIGNALS_DEFAULT},
  {'D', true,  4, GPIO_DRIVE_CAP_2, 8, SIGNALS_DEFAULT},
  {'E', false, 2, GPIO_DRIVE_CAP_2, 4, SIGNALS_DEFAULT},
  {'F', false, 2, GPIO_DRIVE_CAP_2, 8, SIGNALS_DEFAULT},
  {'G', true,  2, GPIO_DRIVE_CAP_2, 4, SIGNALS_DEFAULT},
  {'H', true,  2, GPIO_DRIVE_CAP_2, 8, SIGNALS_DEFAULT},
  {'I', false, 4, GPIO_DRIVE_CAP_1, 8, SIGNALS_DEFAULT},
  {'J', false, 4, GPIO_DRIVE_CAP_3, 8, SIGNALS_DEFAULT},
  {'K', false, 4, GPIO_DRIVE_CAP_0, 8, SIGNALS_DEFAULT},
  {'L', false, 4, GPIO_DRIVE_CAP_1, 8, CONTROL_SOFT},
  {'M', false, 4, GPIO_DRIVE_CAP_1, 8, ALL_SOFT},
  {'N', false, 4, GPIO_DRIVE_CAP_0, 10, SIGNALS_DEFAULT},
  {'O', true,  4, GPIO_DRIVE_CAP_0, 8, SIGNALS_DEFAULT},
  {'P', true,  4, GPIO_DRIVE_CAP_0, 10, SIGNALS_DEFAULT},
  {'Q', false, 4, GPIO_DRIVE_CAP_0, 20, SIGNALS_DEFAULT},
  {'R', false, 4, GPIO_DRIVE_CAP_0, 40, SIGNALS_DEFAULT},
  {'S', false, 4, GPIO_DRIVE_CAP_0, 80, SIGNALS_DEFAULT},
};
constexpr size_t TIMING_PROFILE_COUNT = sizeof(timingProfiles) / sizeof(timingProfiles[0]);
const size_t focusedProfiles[] = {13, 16, 17, 18}; // N, Q, R, S.
constexpr size_t FOCUSED_PROFILE_COUNT = sizeof(focusedProfiles) / sizeof(focusedProfiles[0]);
const TimingProfile STARTUP_TIMING = {'T', true, 1, GPIO_DRIVE_CAP_3, 2, SIGNALS_DEFAULT};
constexpr uint32_t TIMING_TEST_INTERVAL_MS = 12000;
TimingProfile timingBeforeSweep = STARTUP_TIMING;
bool timingSweepActive = false, timingSweepPaused = false;
bool focusedSweep = false;
size_t timingSweepPosition = 0;
size_t timingProfileIndex = 0;
uint32_t timingProfileStarted = 0;

void applyClockDrive(gpio_drive_cap_t drive) {
  const gpio_num_t clockPin = static_cast<gpio_num_t>(panel->getCfg().gpio.clk);
  if (gpio_set_drive_capability(clockPin, drive) != ESP_OK) {
    Serial.println("Could not set panel clock drive strength.");
    return;
  }
  clockDrive = drive;
  Serial.println("Panel clock drive level: " + String(int(drive)));
}

void applySignalDrive(SignalDriveMode mode) {
  const auto& gpio = panel->getCfg().gpio;
  const int8_t pins[] = {gpio.r1, gpio.g1, gpio.b1, gpio.r2, gpio.g2, gpio.b2,
                         gpio.a, gpio.b, gpio.c, gpio.d, gpio.e, gpio.lat, gpio.oe};
  bool success = true;
  for (const int8_t pin : pins) {
    if (pin < 0) continue;
    const bool soft = mode == ALL_SOFT ||
                      (mode == CONTROL_SOFT && (pin == gpio.lat || pin == gpio.oe));
    success &= gpio_set_drive_capability(static_cast<gpio_num_t>(pin),
                                        soft ? GPIO_DRIVE_CAP_1 : GPIO_DRIVE_CAP_3) == ESP_OK;
  }
  if (success) signalDriveMode = mode;
  else Serial.println("Could not set panel signal drive strength.");
}

String jsonString(const String& value) {
  String out = "\"";
  for (size_t i = 0; i < value.length(); ++i) {
    unsigned char c = value[i];
    if (c == '\"' || c == '\\') { out += '\\'; out += char(c); }
    else if (c < 32) { char esc[7]; snprintf(esc, sizeof(esc), "\\u%04x", c); out += esc; }
    else out += char(c);
  }
  return out + "\"";
}

void sendJSON(int code, const String& body) {
  server.sendHeader("Cache-Control", "no-store");
  server.send(code, "application/json", body);
}

String wifiScanResponse() {
  String out = "{\"scanning\":";
  out += (scanInProgress || scanQueued) ? "true" : "false";
  out += ",\"connecting\":";
  out += (connecting || changeWiFiPending) ? "true" : "false";
  out += ",\"networks\":" + scanNetworksJSON;
  if (scanError.length()) out += ",\"error\":" + jsonString(scanError);
  return out + "}";
}

void reportWiFiScan() {
  if (!scanReportToSerial) return;
  Serial.println("[WiFiScan] " + wifiScanResponse());
  scanReportToSerial = false;
}

void updateWiFiScan() {
  if (scanQueued) {
    if (connecting || changeWiFiPending || uint32_t(millis() - wifiRadioChangedAt) < 750) return;
    scanQueued = false;
    scanStartedAt = millis();
    const int16_t result = WiFi.scanNetworks(true, false, false, 300);
    scanInProgress = result == WIFI_SCAN_RUNNING || result >= 0;
    if (!scanInProgress) {
      scanError = "Could not start a Wi-Fi scan. Try Scan again.";
      reportWiFiScan();
      return;
    }
  }
  if (!scanInProgress) return;
  const int16_t count = WiFi.scanComplete();
  if (count == WIFI_SCAN_RUNNING && uint32_t(millis() - scanStartedAt) < 10000) return;
  scanInProgress = false;
  scanError = "";
  if (count < 0) {
    scanError = "The Wi-Fi scan did not finish. Try Scan again.";
  } else {
    std::vector<int16_t> order;
    for (int16_t i = 0; i < count; ++i) order.push_back(i);
    std::sort(order.begin(), order.end(), [](int16_t a, int16_t b) {
      return WiFi.RSSI(a) > WiFi.RSSI(b);
    });
    String selected[20];
    size_t selectedCount = 0;
    scanNetworksJSON = "[";
    for (const int16_t index : order) {
      const String ssid = WiFi.SSID(index);
      if (ssid.isEmpty() || ssid == apName) continue;
      bool duplicate = false;
      for (size_t i = 0; i < selectedCount; ++i) duplicate |= selected[i] == ssid;
      if (duplicate) continue;
      if (selectedCount == 20) break;
      if (selectedCount) scanNetworksJSON += ',';
      selected[selectedCount++] = ssid;
      scanNetworksJSON += "{\"ssid\":" + jsonString(ssid);
      scanNetworksJSON += ",\"rssi\":" + String(WiFi.RSSI(index));
      scanNetworksJSON += ",\"secure\":";
      scanNetworksJSON += WiFi.encryptionType(index) == WIFI_AUTH_OPEN ? "false}" : "true}";
    }
    scanNetworksJSON += ']';
  }
  WiFi.scanDelete();
  reportWiFiScan();
}

void startWiFiScan() {
  if (scanInProgress || scanQueued || connecting || changeWiFiPending) return;
  scanAttempted = true;
  scanError = "";
  scanStartedAt = millis();
  // Wi-Fi mode changes and disconnects complete asynchronously. Give the radio
  // time to settle before starting a scan, without blocking the HTTP server.
  scanQueued = true;
}

void wifiScanRoute() {
  updateWiFiScan();
  const bool refresh = server.hasArg("refresh") &&
                       uint32_t(millis() - scanStartedAt) >= 1000;
  if (!scanAttempted || refresh) startWiFiScan();
  sendJSON((scanInProgress || scanQueued) ? 202 : 200, wifiScanResponse());
}

bool isControlRequest() {
  // Custom header prevents ordinary cross-site forms from changing the display.
  // This is not user authentication: other clients on the LAN can control it.
  return server.header("X-Matrix-Control") == "1";
}

bool requireControlRequest() {
  if (isControlRequest()) return true;
  sendJSON(403, "{\"error\":\"Missing X-Matrix-Control header\"}");
  return false;
}

void showMessage(const char* text) {
  if (receivedContent) return;
  panel->clearScreen();
  panel->setTextSize(1);
  panel->setTextColor(panel->color565(70, 180, 220));
  panel->setCursor(2, 12);
  panel->print(text);
  panel->flipDMABuffer();
}

void showHardwareColorTest() {
  liveHold();
  // Drive RGB888 directly to isolate panel/wiring faults from browser encoding.
  for (int16_t y = 0; y < 32; ++y) {
    for (int16_t x = 0; x < 64; ++x) {
      const bool white = y >= 24;
      panel->drawPixelRGB888(x, y,
                            white || x < 21 ? 255 : 0,
                            white || (x >= 21 && x < 42) ? 255 : 0,
                            white || x >= 42 ? 255 : 0);
    }
  }
  panel->flipDMABuffer();
  receivedContent = true;
  Serial.println("Hardware RGB test: RED | GREEN | BLUE, with a WHITE strip on the bottom 8 rows.");
  Serial.println("G1=GPIO27 B1=GPIO26 G2=GPIO13 B2=GPIO12; brightness=" + String(brightness));
}

void showHardwareWhiteTest() {
  liveHold();
  panel->fillScreenRGB888(255, 255, 255);
  panel->flipDMABuffer();
  receivedContent = true;
  Serial.println("Hardware white test: all 64x32 pixels WHITE; brightness=" + String(brightness));
}

void showHardwarePaletteTest() {
  liveHold();
  const uint8_t grays[] = {0, 32, 64, 96, 128, 180, 220, 255};
  const uint8_t pastels[][3] = {{240, 230, 220}, {255, 240, 200}, {240, 200, 200},
                              {200, 240, 200}, {200, 200, 240}, {200, 240, 240},
                              {240, 200, 240}, {255, 255, 255}};
  for (int16_t y = 0; y < 32; ++y) {
    for (int16_t x = 0; x < 64; ++x) {
      const size_t swatch = x / 8;
      if (y < 16) panel->drawPixelRGB888(x, y, grays[swatch], grays[swatch], grays[swatch]);
      else panel->drawPixelRGB888(x, y, pastels[swatch][0], pastels[swatch][1], pastels[swatch][2]);
    }
  }
  panel->flipDMABuffer();
  receivedContent = true;
  Serial.println("Hardware palette test: top BLACK to WHITE grayscale; bottom CREAM, PALE YELLOW, RED, GREEN, BLUE, CYAN, MAGENTA, WHITE.");
}

void showHardwareTextTest() {
  liveHold();
  panel->clearScreen();
  panel->setTextWrap(false);
  panel->setTextSize(1);
  panel->setTextColor(panel->color565(255, 255, 255));
  panel->setCursor(2, 12);
  panel->print("Hello");
  panel->flipDMABuffer();
  receivedContent = true;
  Serial.println("Hardware text test: static WHITE Hello on BLACK; brightness=" + String(brightness));
}

void showHardwarePurpleTest() {
  liveHold();
  const uint8_t colors[][3] = {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {255, 0, 255},
                             {128, 0, 192}, {64, 0, 96}, {176, 144, 224}, {255, 255, 255}};
  for (int16_t y = 0; y < 32; ++y) {
    for (int16_t x = 0; x < 64; ++x) {
      const auto& color = colors[x / 8];
      if (y < 16) panel->drawPixelRGB888(x, y, color[0], color[1], color[2]);
      else panel->drawPixel(x, y, panel->color565(color[0], color[1], color[2]));
    }
  }
  panel->flipDMABuffer();
  receivedContent = true;
  Serial.println("Hardware purple test: RED GREEN BLUE MAGENTA PURPLE DARK-PURPLE LAVENDER WHITE.");
  Serial.println("Top=direct RGB888; bottom=RGB565 like browser uploads. Magenta/purple/dark-purple have zero green input.");
}

void applyTimingProfile(const TimingProfile& profile) {
  // Temporarily blank both buffers while changing the clock routing and divider.
  panel->setBrightness8(0);
  const int clockSignal = ESP32_I2S_DEVICE == I2S_NUM_0 ? I2S0O_WS_OUT_IDX : I2S1O_WS_OUT_IDX;
  gpio_matrix_out(panel->getCfg().gpio.clk, clockSignal, profile.phase, false);
  getDev()->clkm_conf.clkm_div_num = profile.divider;
  runtimeClockPhase = profile.phase;
  panel->setLatBlanking(profile.blanking);
  applySignalDrive(profile.signals);
  applyClockDrive(profile.drive);
}

void showTimingProfile() {
  const TimingProfile& profile = timingProfiles[timingProfileIndex];
  applyTimingProfile(profile);
  panel->clearScreen();
  panel->setTextWrap(false);
  panel->setTextSize(1);
  panel->setTextColor(panel->color565(255, 255, 255));
  panel->setCursor(2, 0);
  panel->print("TEST ");
  panel->print(profile.id);
  panel->setCursor(2, 12);
  panel->print("Hello");
  panel->setCursor(2, 24);
  panel->print("Hello");
  panel->drawFastVLine(48, 12, 20, panel->color565(255, 255, 255));
  panel->flipDMABuffer();
  panel->setBrightness8(brightness);
  receivedContent = true;
  timingProfileStarted = millis();
  // The DMA chain stays unchanged during the sweep, so scan refresh scales
  // directly with clock frequency. This is an estimate, not a measurement.
  const float estimatedRefresh = float(panel->calculated_refresh_rate) *
                                 STARTUP_TIMING.divider / profile.divider;
  Serial.printf("TIMING TEST %c: clock=%.2f MHz phase=%u blanking=%u drive=%u signals=%u brightness=%u estimated_refresh=%.1f Hz\n",
                profile.id, 40.0 / profile.divider, unsigned(profile.phase),
                unsigned(profile.blanking), unsigned(profile.drive), unsigned(profile.signals),
                unsigned(brightness), double(estimatedRefresh));
}

void startTimingSweep(bool focused = false) {
  liveHold();
  if (!timingSweepActive) {
    timingBeforeSweep = {'-', runtimeClockPhase, panel->getCfg().latch_blanking,
                         clockDrive, uint8_t(getDev()->clkm_conf.clkm_div_num), signalDriveMode};
  }
  timingSweepActive = true;
  timingSweepPaused = false;
  focusedSweep = focused;
  timingSweepPosition = 0;
  timingProfileIndex = focused ? focusedProfiles[0] : 0;
  Serial.println(focused
                 ? "Slow-clock sweep: N,Q,R,S, 12 seconds each. P=pause/resume N=next X=stop."
                 : "Timing sweep: tests A-S, 12 seconds each, repeating. P=pause/resume N=next X=stop.");
  showTimingProfile();
}

void stopTimingSweep(bool showText = false) {
  if (!timingSweepActive) return;
  timingSweepActive = false;
  timingSweepPaused = false;
  applyTimingProfile(timingBeforeSweep);
  if (showText) showHardwareTextTest();
  panel->setBrightness8(brightness);
  Serial.println("Timing sweep stopped; previous timing restored.");
}

void nextTimingProfile() {
  timingSweepPosition = (timingSweepPosition + 1) %
                        (focusedSweep ? FOCUSED_PROFILE_COUNT : TIMING_PROFILE_COUNT);
  timingProfileIndex = focusedSweep ? focusedProfiles[timingSweepPosition] : timingSweepPosition;
  showTimingProfile();
}

void updateTimingSweep() {
  if (timingSweepActive && !timingSweepPaused &&
      uint32_t(millis() - timingProfileStarted) >= TIMING_TEST_INTERVAL_MS) {
    nextTimingProfile();
  }
}

void startSetupAP() {
  if (apRunning) return;
  WiFi.mode(WIFI_AP_STA);
  apRunning = WiFi.softAP(apName.c_str(), apPassword.c_str());
  if (!apRunning) { Serial.println("Setup Wi-Fi failed to start. Reset the ESP32."); return; }
  setupDNS.setTTL(60);
  setupDNS.start(53, "*", WiFi.softAPIP());
  wifiRadioChangedAt = millis();
  setupScreenWasVisible = false;
  Serial.println("\n--- Wi-Fi setup ---");
  Serial.println("Network: " + apName);
  Serial.println("Password: " + apPassword);
  Serial.println("Open http://" + WiFi.softAPIP().toString());
  drawWiFiScreen();
}

void showDirectAccess() {
  startSetupAP();
  if (!apRunning) return;
  directNotice = true;
  directNoticeAt = millis();
  setupScreenWasVisible = false;
  drawWiFiScreen();
}

void beginHomeWiFi() {
  if (savedSSID.isEmpty()) { connecting = false; startSetupAP(); return; }
  WiFi.disconnect();
  WiFi.setAutoReconnect(true);
  WiFi.begin(savedSSID.c_str(), savedPassword.c_str());
  connectStarted = millis();
  connecting = true;
  Serial.println("Connecting to " + savedSSID + " (2.4 GHz)...");
}

void updateWiFi() {
  if (changeWiFiPending && int32_t(millis() - changeWiFiAt) >= 0) {
    changeWiFiPending = false;
    startSetupAP(); // Retain a recovery path while trying new credentials.
    beginHomeWiFi();
  }
  bool connected = WiFi.status() == WL_CONNECTED;
  static uint32_t nextListenAttempt = 0;
  if (!connected && !apRunning && server.listening()) server.stop();
  if ((connected || apRunning) && !server.listening() &&
      (!nextListenAttempt || int32_t(millis() - nextListenAttempt) >= 0)) {
    server.begin();
    nextListenAttempt = millis() + 2000;
    Serial.println(server.listening() ? "Matrix web server started." : "Waiting to open HTTP port 80.");
  }
  if (connected && !wasConnected) {
    connecting = false;
    if (mdnsRunning) MDNS.end();
    mdnsRunning = MDNS.begin(hostname.c_str());
    if (mdnsRunning) MDNS.addService("http", "tcp", 80);
    Serial.println("\nOpen http://" + WiFi.localIP().toString());
    Serial.printf("Station channel=%d RSSI=%d dBm gateway=%s\n",
                  WiFi.channel(), WiFi.RSSI(), WiFi.gatewayIP().toString().c_str());
    Serial.println("Also try http://" + hostname + ".local");
    connectedNoticeAt = millis();
    setupScreenWasVisible = false;
    showMessage("READY");
  } else if (!connected && wasConnected) {
    if (mdnsRunning) { MDNS.end(); mdnsRunning = false; }
    connecting = true;
    connectStarted = millis();
  }
  if (!connected && connecting && millis() - connectStarted > WIFI_CONNECT_TIMEOUT_MS) {
    // Stop retrying while the setup page scans or tries a different network.
    WiFi.setAutoReconnect(false);
    WiFi.disconnect(false, false);
    wifiRadioChangedAt = millis();
    connecting = false;
    startSetupAP();
  }
  wasConnected = connected;
}

// Stream the JSON in fixed-size chunks. Classic Bluetooth can leave too
// little contiguous heap for a full status document plus its serialized copy.
class StatusWriter {
  char buffer[256];
  size_t used = 0;
public:
  void flush() { if (used) { server.sendContent(buffer, used); used = 0; } }
  size_t write(uint8_t c) { return write(&c, 1); }
  size_t write(const uint8_t* bytes, size_t count) {
    const size_t original = count;
    while (count) {
      const size_t n = std::min(count, sizeof(buffer) - used);
      memcpy(buffer + used, bytes, n); used += n; bytes += n; count -= n;
      if (used == sizeof(buffer)) flush();
    }
    return original;
  }
};
void fillPanelStatus(JsonDocument& doc) {
  auto root = doc.to<JsonObject>();
  const bool connected = WiFi.status() == WL_CONNECTED;
  root["width"] = 64; root["height"] = 32; root["connected"] = connected;
  root["rotation"] = panel->getRotation() == HALF_TURN ? 180 : 0;
  root["firmware"] = ESPMAT_VERSION;
  root["ip"] = connected ? WiFi.localIP().toString() : "";
  root["hostname"] = hostname + ".local"; root["ssid"] = savedSSID;
  root["ap"] = apRunning ? apName : ""; root["connecting"] = connecting || changeWiFiPending;
  root["setupIp"] = apRunning ? WiFi.softAPIP().toString() : "";
  root["brightness"] = brightness; root["frames"] = framesReceived; root["freeHeap"] = ESP.getFreeHeap();
  liveFillStatus(root);
}
using PanelStatusDocument = StaticJsonDocument<3840>;
static __attribute__((noinline)) void printPanelStatus() {
  PanelStatusDocument snapshot; fillPanelStatus(snapshot);
  Serial.print("[PanelStatus] "); serializeJson(snapshot, Serial); Serial.println();
}
void statusRoute() {
  PanelStatusDocument doc; fillPanelStatus(doc);
  if (doc.overflowed()) { sendJSON(503, "{\"error\":\"Status exceeded its buffer.\"}"); return; }
  server.sendHeader("Cache-Control", "no-store");
  server.setContentLength(measureJson(doc));
  server.send(200, "application/json", "");
  StatusWriter writer; serializeJson(doc, writer); writer.flush();
}

void uploadFrame() {
  HTTPUpload& upload = server.upload();
  if (upload.status == UPLOAD_FILE_START) {
    ++uploadFiles;
    if (uploadFiles == 1) incomingFrame.start();
    if (uploadFiles != 1 || upload.name != "frame" || !isControlRequest()) incomingFrame.reject();
  } else if (upload.status == UPLOAD_FILE_WRITE) {
    incomingFrame.append(upload.buf, upload.currentSize);
  } else if (upload.status == UPLOAD_FILE_END) {
    incomingFrame.finish();
  } else if (upload.status == UPLOAD_FILE_ABORTED) {
    incomingFrame.reject();
    uploadFiles = 0;
  }
}

void finishFrame() {
  const bool valid = uploadFiles == 1 && incomingFrame.valid();
  uploadFiles = 0;
  if (!requireControlRequest()) return;
  if (!valid) {
    sendJSON(400, "{\"error\":\"Upload one frame file of exactly 4096 RGB565-LE bytes\"}");
    return;
  }
  stopTimingSweep();
  hideSpeakerSpectrum();
  liveHold();
  for (size_t y = 0; y < MatrixProtocol::HEIGHT; ++y)
    for (size_t x = 0; x < MatrixProtocol::WIDTH; ++x)
      panel->drawPixel(x, y, incomingFrame.pixel(y * MatrixProtocol::WIDTH + x));
  panel->flipDMABuffer();
  receivedContent = true;
  ++framesReceived;
  sendJSON(200, "{\"ok\":true,\"frames\":" + String(framesReceived) + "}");
  incomingFrame.reject();
}

void brightnessRoute() {
  if (!requireControlRequest()) return;
  String value = server.arg("value");
  bool valid = value.length() >= 1 && value.length() <= 3;
  for (size_t i = 0; i < value.length(); ++i) valid &= value[i] >= '0' && value[i] <= '9';
  int number = value.toInt();
  if (!valid || number > 255) { sendJSON(400, "{\"error\":\"Brightness must be 0 to 255\"}"); return; }
  stopTimingSweep();
  brightness = uint8_t(number);
  liveSetBrightness(brightness);
  sendJSON(200, "{\"ok\":true}");
}

void orientationRoute() {
  if (!requireControlRequest()) return;
  const String value = server.arg("degrees");
  if (value != "0" && value != "180") {
    sendJSON(400, "{\"error\":\"Use 0 or 180 degrees.\"}");
    return;
  }
  const bool flipped = value == "180";
  const bool changed = flipped != (panel->getRotation() == HALF_TURN);
  if (changed && !settings.putBool("flip180", flipped)) {
    sendJSON(500, "{\"error\":\"Save failed.\"}");
    return;
  }
  sendJSON(200, "{\"ok\":true}");
  if (changed) {
    delay(200); // Let the network task deliver the acknowledgement before reset.
    ESP.restart();
  }
}

void wifiRoute() {
  if (!requireControlRequest()) return;
  if (scanInProgress || scanQueued) {
    sendJSON(409, "{\"error\":\"Wait for the Wi-Fi scan to finish, then connect.\"}");
    return;
  }
  String ssid = server.arg("ssid"), password = server.arg("password");
  if (ssid.isEmpty() || ssid.length() > 32 || password.length() > 63 ||
      (password.length() && password.length() < 8)) {
    sendJSON(400, "{\"error\":\"Choose a network and enter its password (8-63 characters), or leave it empty for an open network\"}");
    return;
  }
  // Preferences survives power loss; passwords are never included in API responses.
  const bool stored = settings.putString("ssid", ssid) > 0 &&
                      settings.putString("password", password) > 0;
  if (!stored) { sendJSON(500, "{\"error\":\"Could not save Wi-Fi settings\"}"); return; }
  savedSSID = ssid;
  savedPassword = password;
  changeWiFiPending = true;
  changeWiFiAt = millis() + 500;
  sendJSON(200, "{\"ok\":true,\"message\":\"Saved; connecting now. Watch the connection status.\"}");
}

void liveRoute() {
  if (!requireControlRequest()) return;
  String error;
  LiveRequest request;
  request.mode = server.arg("mode"); request.theme = server.arg("theme");
  request.target = server.arg("target"); request.palette = server.arg("palette");
  request.layout = server.arg("layout"); request.motion = server.arg("motion");
  request.city = server.arg("city"); request.key = server.arg("key");
  request.refresh = server.arg("refresh"); request.locate = server.hasArg("locate");
  if (!liveConfigure(request, error)) {
    sendJSON(400, "{\"error\":" + jsonString(error) + "}");
    return;
  }
  if (request.mode.length() && request.mode != "save") hideSpeakerSpectrum();
  sendJSON(200, "{\"ok\":true}");
}

enum class PageCoding { Identity, Gzip, Unavailable };

PageCoding pageCoding(String accepted) {
  accepted.toLowerCase();
  accepted.replace(" ", "");
  accepted.replace("\t", "");
  float gzip = -1, identity = -1, wildcard = -1;
  for (int start = 0; start < int(accepted.length());) {
    int end = accepted.indexOf(',', start);
    if (end < 0) end = accepted.length();
    String token = accepted.substring(start, end);
    const int parameter = token.indexOf(';');
    float quality = 1;
    if (parameter >= 0) {
      const String option = token.substring(parameter + 1);
      quality = option.startsWith("q=") ? option.substring(2).toFloat() : 0;
      token.remove(parameter);
    }
    if (token == "gzip") gzip = quality;
    else if (token == "identity") identity = quality;
    else if (token == "*") wildcard = quality;
    start = end + 1;
  }
  if (gzip < 0) gzip = wildcard;
  if (gzip > 0 && gzip >= identity) return PageCoding::Gzip;
  if (identity > 0 || (identity < 0 && wildcard != 0)) return PageCoding::Identity;
  return PageCoding::Unavailable;
}

// Keep the accepted socket alive after WebServer returns. Send at most one
// block per loop so Bluetooth commands, the display and USB keep running when
// TCP has to wait for radio airtime or for a free packet buffer.
struct PageTransfer {
  WiFiClient client;
  IPAddress peer;
  const char* bytes = nullptr;
  const char* name = nullptr;
  size_t size = 0, sent = 0;
  uint32_t progressAt = 0;
  void tick() {
    const size_t count = std::min(size_t(1024), size - sent);
    const int n = ::send(client.fd(), bytes + sent, count, MSG_DONTWAIT);
    if (n > 0) {
      sent += size_t(n);
      progressAt = millis();
      if (sent < size) return;
    } else if (n < 0 && (errno == EWOULDBLOCK || errno == EAGAIN || errno == ENOBUFS || errno == ENOMEM)
               && millis() - progressAt < 6000) {
      return;
    }
    Serial.printf("[Web] %s peer=%u.%u.%u.%u %u/%u bytes\n", name,
                  peer[0], peer[1], peer[2], peer[3], unsigned(sent), unsigned(size));
    if (sent == size && peer != IPAddress(127, 0, 0, 1)) directNotice = false;
    client.stop();
    bytes = nullptr;
  }
} pageTransfer;

void sendPanelAsset(const char* bytes, size_t size, const char* contentType, const char* name) {
  pageTransfer.bytes = bytes; pageTransfer.size = size; pageTransfer.name = name;
  pageTransfer.sent = 0;
  pageTransfer.client = server.client();
  pageTransfer.peer = pageTransfer.client.remoteIP();
  server.setContentLength(size);
  server.send(200, contentType, "");
  pageTransfer.progressAt = millis();
}

void sendPage(const char* page) {
  const bool music = page == MUSIC_UI;
  const PageCoding coding = pageCoding(server.header("Accept-Encoding"));
  server.sendHeader("Vary", "Accept-Encoding");
  if (coding == PageCoding::Unavailable) {
    server.send(406, "text/plain", "This controller serves gzip or uncompressed HTML.");
    return;
  }
  const bool gzip = coding == PageCoding::Gzip;
  server.sendHeader("Cache-Control", "no-store");
  server.sendHeader("X-Content-Type-Options", "nosniff");
  server.sendHeader("X-Frame-Options", "DENY");
  server.sendHeader("Referrer-Policy", "no-referrer");
  if (gzip) server.sendHeader("Content-Encoding", "gzip");
  const char* bytes = gzip ? (music ? MUSIC_UI_GZIP : WEB_UI_GZIP) : page;
  const size_t size = gzip ? (music ? sizeof(MUSIC_UI_GZIP) : sizeof(WEB_UI_GZIP)) - 1
                           : (music ? sizeof(MUSIC_UI) : sizeof(WEB_UI)) - 1;
  sendPanelAsset(bytes, size, "text/html; charset=utf-8", music ? "music" : "panel");
}

void setup() {
  Serial.begin(115200);
  delay(500);
  prepareSpeakerMemory();
  HUB75_I2S_CFG config(64, 32, 1);
  config.gpio.r1 = 25;
  // Correct the green/blue order observed on this Matrix Studio panel.
  config.gpio.g1 = 27;
  config.gpio.b1 = 26;
  config.gpio.r2 = 14;
  config.gpio.g2 = 13;
  config.gpio.b2 = 12;
  config.gpio.a = 23;
  config.gpio.b = 19;
  config.gpio.c = 5;
  config.gpio.d = 17;
  config.gpio.e = -1;
  config.gpio.lat = 4;
  config.gpio.oe = 15;
  config.gpio.clk = 16;
  config.driver = HUB75_I2S_CFG::SHIFTREG; // Validated with this panel.
  config.clkphase = STARTUP_TIMING.phase;
  // Match DMA refresh calculations to the selected startup output. This version's
  // classic ESP32 bus driver needs the actual divider override after begin().
  config.i2sspeed = static_cast<HUB75_I2S_CFG::clk_speed>(40000000 / STARTUP_TIMING.divider);
  config.latch_blanking = STARTUP_TIMING.blanking;
  config.double_buff = true;
  config.setPixelColorDepthBits(PIXEL_COLOR_DEPTH_BITS);
  panel = new MatrixPanel_I2S_DMA(config);
  if (!panel->begin()) {
    Serial.println("Panel initialization failed. Check DMA memory and library installation.");
    while (true) delay(1000);
  }
  // Apply the settings validated by the local HUB75 hardware test.
  applyTimingProfile(STARTUP_TIMING);
  panel->setBrightness8(brightness);
  Serial.println("Startup profile T: 20 MHz, clkphase=true, latch blanking=1, clock drive=3.");
  Serial.println("Calculated panel refresh: " + String(panel->calculated_refresh_rate) + " Hz.");
  Serial.println("Panel colour depth and compiled CIE table: " + String(PIXEL_COLOR_DEPTH_BITS) + " bits.");
  Serial.printf("Panel colour pins: R1=%d G1=%d B1=%d R2=%d G2=%d B2=%d\n",
                config.gpio.r1, config.gpio.g1, config.gpio.b1,
                config.gpio.r2, config.gpio.g2, config.gpio.b2);
  if (!settings.begin("matrix-ui", false)) {
    Serial.println("Could not open settings storage.");
    while (true) delay(1000);
  }
  panel->setRotation(settings.getBool("flip180", true) ? HALF_TURN : 0);
  showMessage("STARTING");
  char suffix[7];
  snprintf(suffix, sizeof(suffix), "%06lx", (unsigned long)(ESP.getEfuseMac() & 0xFFFFFF));
  hostname = "matrix-" + String(suffix);
  apName = "Matrix-" + String(suffix);
  apPassword = settings.getString("apPassword", "");
  if (apPassword.length() < 8) {
    char generated[13];
    snprintf(generated, sizeof(generated), "%08lx%04lx", (unsigned long)esp_random(),
             (unsigned long)(esp_random() & 0xFFFF));
    apPassword = generated;
    if (!settings.putString("apPassword", apPassword)) {
      Serial.println("Could not persist setup password.");
      while (true) delay(1000);
    }
  }
  savedSSID = settings.getString("ssid", "");
  savedPassword = settings.getString("password", "");
  liveBegin(settings, panel);
  WiFi.setHostname(hostname.c_str()); // Must precede WiFi.mode().
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  beginHomeWiFi();

  const char* headers[] = {"X-Matrix-Control", "Accept-Encoding", "Origin"};
  server.collectHeaders(headers, 3);
  registerFirmwareUpdate(server);
  RemoteMessages::begin(server,settings);
  const auto panelTools = []() { sendPage(WEB_UI); };
  server.on("/", HTTP_GET, []() { sendPage(wifiSetupVisible() ? WEB_UI : MUSIC_UI); });
  server.on("/music", HTTP_GET, []() { sendPage(MUSIC_UI); });
  server.on("/radio", HTTP_GET, [](){
    server.sendHeader("Referrer-Policy","same-origin");server.sendHeader("X-Frame-Options","DENY");
    server.sendHeader("Cache-Control","no-store");
    server.send_P(200,"text/html; charset=utf-8",radioPage);
  });
  server.on("/api/radio", HTTP_GET, [](){
    StaticJsonDocument<1536> doc;liveRadioStatus(doc.to<JsonObject>());
    String body;serializeJson(doc,body);sendJSON(200,body);
  });
  server.on("/api/radio/frame", HTTP_GET, [](){
    const uint8_t* frame=liveRetroFrame();server.sendHeader("Cache-Control","no-store");
    if(!frame){server.send(204,"text/plain","");return;}
    server.setContentLength(1072);server.send(200,"application/octet-stream","");
    server.sendContent(reinterpret_cast<const char*>(frame),1072);
  });
  server.on("/api/radio/spotify", HTTP_POST, [](){
    if(!requireControlRequest())return;
    const String action=server.arg("action");
    if(action=="forget"){
      if(!SpotifyDisplay::forget()){sendJSON(500,"{\"error\":\"Dissociation impossible.\"}");return;}
    }else if(!WiFi.isConnected()){sendJSON(409,"{\"error\":\"Connecte la matrice au Wi-Fi de la maison.\"}");return;}
    else if(action=="authorize"){
      const String url=SpotifyDisplay::authorize(server.arg("client"));
      if(url.isEmpty()){sendJSON(400,"{\"error\":\"Vérifie les 32 caractères du Client ID public.\"}");return;}
      sendJSON(200,"{\"url\":"+jsonString(url)+"}");return;
    }else if(action=="complete"){
      if(!SpotifyDisplay::complete(server.arg("state"),server.arg("code"))){
        sendJSON(400,"{\"error\":\"Retour invalide ou expiré. Recommence l’association.\"}");return;}
    }else{sendJSON(400,"{\"error\":\"Action inconnue.\"}");return;}
    sendJSON(200,"{\"ok\":true}");
  });
  server.on("/panel", HTTP_GET, panelTools);
  server.on("/setup", HTTP_GET, panelTools);
  server.on("/inge", HTTP_GET, panelTools);
  server.on("/art/dernier11.bin", HTTP_GET, [](){
    sendPanelAsset(reinterpret_cast<const char*>(NightBus::data), NightBus::end - NightBus::data,
                   "application/octet-stream", "dernier11");
  });
  server.on("/art/street-designs.bin", HTTP_GET, [](){
    sendPanelAsset(reinterpret_cast<const char*>(NightBus::designs),NightBus::designsEnd-NightBus::designs,
                   "application/octet-stream","street-designs");
  });
  server.on("/art/retro-radio.bin",HTTP_GET,[](){
    sendPanelAsset(reinterpret_cast<const char*>(retroArtStart),retroArtEnd-retroArtStart,"application/octet-stream","retro-radio");
  });
  registerSpeakerRoutes(server, settings);
  server.on("/api/status", HTTP_GET, statusRoute);
  server.on("/api/wifi/scan", HTTP_GET, wifiScanRoute);
  server.on("/api/frame", HTTP_POST, finishFrame, uploadFrame);
  server.on("/api/brightness", HTTP_POST, brightnessRoute);
  server.on("/api/orientation", HTTP_POST, orientationRoute);
  server.on("/api/wifi", HTTP_POST, wifiRoute);
  server.on("/api/live", HTTP_POST, liveRoute);
  server.on("/api/stop-design", HTTP_POST, [](){
    if(!requireControlRequest())return;
    const int design=Acacias::designIndex(server.arg("design").c_str());
    if(design<0){sendJSON(400,"{\"error\":\"Décor inconnu.\"}");return;}
    if(!liveStreetDesign(design)){sendJSON(500,"{\"error\":\"Enregistrement du décor impossible.\"}");return;}
    hideSpeakerSpectrum();
    sendJSON(200,"{\"ok\":true}");
  });
  server.on("/api/stop-preview", HTTP_POST, [](){
    if(!requireControlRequest())return;
    const String clock=server.arg("time");
    if(!liveStreetPreview(clock,server.arg("line11"),server.arg("corol"),server.arg("weather"),server.arg("design"))) {
      sendJSON(400,"{\"error\":\"Vérifie le décor, l’heure, la météo et les attentes (0 à 4320 minutes).\"}");
      return;
    }
    if(clock!="live")hideSpeakerSpectrum();
    sendJSON(200,"{\"ok\":true}");
  });
  server.on("/api/gift", HTTP_POST, [](){
    if(!requireControlRequest())return;
    DynamicJsonDocument doc(2048);
    const String body=server.arg("plain");
    if(body.length()>1800 || deserializeJson(doc,body) || !doc.is<JsonObject>()){
      sendJSON(400,"{\"error\":\"Invalid gift settings JSON.\"}");return;
    }
    String error;
    if(!liveGiftConfigure(doc.as<JsonObjectConst>(),error)){sendJSON(400,"{\"error\":"+jsonString(error)+"}");return;}
    if (doc.containsKey("action") && doc["action"] != "save") hideSpeakerSpectrum();
    sendJSON(200,"{\"ok\":true}");
  });
  server.onNotFound([]() {
    if (wifiSetupVisible() && server.method() == HTTP_GET &&
        !server.uri().startsWith("/api/")) {
      server.sendHeader("Location", "http://" + WiFi.softAPIP().toString() + "/setup", true);
      server.send(302, "text/plain", "Open the Wi-Fi setup page.");
    } else {
      sendJSON(404, "{\"error\":\"Not found\"}");
    }
  });
  Serial.println("Send u to check the music page over HTTP, or a for direct Wi-Fi access.");
  Serial.println("Send T for RGB, W for full-panel white, G for grayscale/pastels, V for purple comparison, H for white Hello, or C to toggle clock drive.");
  Serial.println("Send F for slow-clock tests N,Q,R,S or S for all A-S; P=pause/resume N=next X=stop.");
  Serial.println("Send L to list nearby Wi-Fi networks without changing saved settings.");
  // BOOT on a classic ESP32 dev board is GPIO0, active low, and unused by the panel.
  pinMode(0, INPUT_PULLUP);
}

void pollModeButton() {
  static Gift::Button button;
  static uint32_t downAt = 0;
  static bool directShown = false;
  const uint32_t now = millis();
  const bool pressed = digitalRead(0) == LOW;
  if (!pressed) { downAt = 0; directShown = false; }
  else if (!downAt) downAt = now;
  else if (!directShown && now - downAt >= 6000) {
    directShown = true;
    showDirectAccess();
  }
  const int event=button.update(pressed,now);
  if(!event)return;
  stopTimingSweep();
  hideSpeakerSpectrum();
  if(event==2)liveSurprise();else liveNextMode();
}

void loop() {
  if (Serial.available()) {
    const char command = Serial.read();
    if (command == 'T') { stopTimingSweep(); showHardwareColorTest(); }
    else if (command == 'W') { stopTimingSweep(); showHardwareWhiteTest(); }
    else if (command == 'G') { stopTimingSweep(); showHardwarePaletteTest(); }
    else if (command == 'V') { stopTimingSweep(); showHardwarePurpleTest(); }
    else if (command == 'H') { stopTimingSweep(); showHardwareTextTest(); }
    else if (command == 'C') {
      stopTimingSweep();
      const gpio_drive_cap_t alternate = STARTUP_TIMING.drive == GPIO_DRIVE_CAP_3 ? GPIO_DRIVE_CAP_0 : GPIO_DRIVE_CAP_3;
      applyClockDrive(clockDrive == STARTUP_TIMING.drive ? alternate : STARTUP_TIMING.drive);
    }
    else if (command == 'S') startTimingSweep();
    else if (command == 'F') startTimingSweep(true);
    else if (command == 'P' && timingSweepActive) {
      timingSweepPaused = !timingSweepPaused;
      timingProfileStarted = millis();
      Serial.printf("Timing sweep %s on test %c.\n", timingSweepPaused ? "paused" : "resumed",
                    timingProfiles[timingProfileIndex].id);
    }
    else if (command == 'N' && timingSweepActive) nextTimingProfile();
    else if (command == 'X') stopTimingSweep(true);
    else if (command == 'L') {
      scanReportToSerial = true;
      startWiFiScan();
      if (!scanInProgress && !scanQueued) {
        Serial.println("[WiFiScan] " + wifiScanResponse());
        scanReportToSerial = false;
      }
    } else if (command == 's') printPanelStatus();
    else if (command == 'u' || command == 'U') ControllerCheck::start(command == 'u');
    else if (command == 'a') showDirectAccess();
    else if (command == 'n') {
      stopTimingSweep(); hideSpeakerSpectrum(); directNotice = false;
      liveNightBus();
    }
    else handleSpeakerSerial(command);
  }
  if (apRunning) setupDNS.processNextRequest();
  if (directNotice && millis() - directNoticeAt >= 120000) directNotice = false;
  if (pageTransfer.bytes) pageTransfer.tick();
  else server.handleClient();
  updateWiFi();
  updateWiFiScan();
  updateBluetoothSpeaker();
  const char* updatePin=firmwarePairingCode();
  if (const char* code = updatePin?updatePin:RemoteMessages::pairingCode()) {
    static uint32_t lastDraw = 0;
    if (millis() - lastDraw >= 200) {
      lastDraw = millis();
      panel->fillScreen(0);
      panel->setFont(&TomThumb);
      panel->setTextSize(1);
      setupLine(updatePin?"CODE MAJ":"APPAREIL", 1, panel->color565(70, 195, 230));
      if(!updatePin)setupLine(RemoteMessages::fingerprint(),9,panel->color565(255,175,85));
      panel->setFont(nullptr);
      setupLine(code, updatePin?16:20, panel->color565(255, 240, 200));
      panel->flipDMABuffer();
    }
    delay(1);
    return;
  }
  updateTimingSweep();
  pollModeButton();
  const bool reserved = timingSweepActive || wifiScreenVisible();
  const bool spectrum = drawSpeakerSpectrum(*panel, !reserved);
  liveTick(reserved || spectrum);
  drawWiFiScreen();
  delay(1);
}
