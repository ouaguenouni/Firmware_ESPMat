#include "BluetoothSpeaker.h"
#include "AudioSpectrum.h"
#include "AudioVisualizer.h"
#include "DemoSong.h"
#include "LineInput.h"
#include "PhoneAudioRelay.h"
#include "PhoneMusic.h"
#include "live.h"
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <atomic>
#include <esp_bt.h>
#include <esp_bt_main.h>
#include <esp_bt_device.h>
#include <esp_gap_bt_api.h>
#include <esp_a2dp_api.h>
#include <esp32-hal-bt.h>
#include <WiFi.h>
#include <math.h>
#include <esp_heap_caps.h>
#include <lwip/sockets.h>

extern void sendJSON(int code, const String& body);
extern String jsonString(const String& value);
extern bool requireControlRequest();
extern void sendPanelAsset(const char* bytes, size_t size, const char* contentType, const char* name);

namespace {
enum class Command { None, Scan, Connect, Disconnect };
enum class MediaState { Idle, Checking, Starting, Running, Suspending };
enum class AudioKind { Tone, Line, Demo, File };
extern const uint8_t demoWav[] asm("_binary_media_summer_park_wav_start");
extern const uint8_t demoWavEnd[] asm("_binary_media_summer_park_wav_end");
const DemoSong::Clip demo(demoWav, uintptr_t(demoWavEnd) - uintptr_t(demoWav));
struct Device { uint8_t address[6]; char name[64]; int rssi; };
portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
WebServer* web = nullptr;
Preferences* preferences = nullptr;
Device saved = {};
bool rememberPeer = false;
// Scan results are touched only during discovery or a status snapshot.
RTC_SLOW_ATTR Device devices[16] = {};
Device target = {};
size_t deviceCount = 0;
bool enabled = false, ready = false, scanning = false, desiredScan = false;
bool connectPending = false, connected = false, disconnecting = false;
bool failed = false, audioRequested = false;
MediaState mediaState = MediaState::Idle;
AudioKind audioKind = AudioKind::Tone;
bool showSpectrum = false;
std::atomic<bool> windowReady{false};
uint32_t capturedVersion = 0;
int16_t samples[AudioSpectrum::count];
AudioVisualizer::State visuals;
AudioVisualizer::Mode visualMode = AudioVisualizer::Mode::Bars;
bool previewRunning = false; // Main loop owns the no-speaker demo clock.
uint32_t previewStarted = 0, demoId = 0, demoFrames = 0;
bool lineOpen = false;
PhoneAudioRelay::State phoneRelay;
// One NVS byte commits both the mode and the output level for its next boot.
constexpr uint8_t RELAY_OFF = 255;
uint32_t lineSamples = 0;
PhoneMusic::Stream fileMusic;
// The original ESP32 can access this otherwise unused instruction-memory
// section in aligned words. Keep byte-addressable heap available for TCP/A2DP.
constexpr unsigned fileCapacity = 64;
alignas(4) uint32_t fileWords[fileCapacity * PhoneMusic::blockBytes / 4] __attribute__((section(".iram.bss")));
bool fileActive = false;
uint32_t fileId = 0, filePacketAt = 0;
bool fileCancelled = false;
bool turnOff = false, profileStopping = false, drewLast = false;
uint32_t audioVersion = 0;
uint32_t startedAt = 0, connectAt = 0, audioAt = 0, disconnectAt = 0;
uint32_t suspendAt = 0;
uint8_t testVolume = 25;
Command pending = Command::None;
char errorMessage[128] = {};
constexpr uint32_t SAMPLE_RATE = 44100, TONE_SAMPLES = SAMPLE_RATE * 3;
static_assert(SAMPLE_RATE == DemoSong::outputRate, "The demo must match the A2DP rate");

void setError(const char* message) {
  portENTER_CRITICAL(&lock);
  snprintf(errorMessage, sizeof(errorMessage), "%s", message);
  audioRequested = false; ++audioVersion;
  portEXIT_CRITICAL(&lock);
  Serial.printf("Bluetooth speaker: %s\n", message);
}
String addressString(const uint8_t* address) {
  char out[18];
  snprintf(out, sizeof(out), "%02X:%02X:%02X:%02X:%02X:%02X",
           address[0], address[1], address[2], address[3], address[4], address[5]);
  return out;
}
void recordDevice(esp_bt_gap_cb_param_t* param) {
  Device found = {}; found.rssi = -127;
  memcpy(found.address, param->disc_res.bda, 6);
  uint32_t cod = 0;
  for (int i = 0; i < param->disc_res.num_prop; ++i) {
    auto& prop = param->disc_res.prop[i];
    if (prop.type == ESP_BT_GAP_DEV_PROP_COD) memcpy(&cod, prop.val, sizeof(cod));
    else if (prop.type == ESP_BT_GAP_DEV_PROP_RSSI) found.rssi = *static_cast<int8_t*>(prop.val);
    else if (prop.type == ESP_BT_GAP_DEV_PROP_BDNAME) {
      const size_t length = std::min(size_t(prop.len), sizeof(found.name) - 1);
      memcpy(found.name, prop.val, length); found.name[length] = 0;
    } else if (prop.type == ESP_BT_GAP_DEV_PROP_EIR) {
      uint8_t length = 0;
      uint8_t* name = esp_bt_gap_resolve_eir_data(static_cast<uint8_t*>(prop.val), ESP_BT_EIR_TYPE_CMPL_LOCAL_NAME, &length);
      if (!name) name = esp_bt_gap_resolve_eir_data(static_cast<uint8_t*>(prop.val), ESP_BT_EIR_TYPE_SHORT_LOCAL_NAME, &length);
      if (name) {
        const size_t count = std::min(size_t(length), sizeof(found.name) - 1);
        memcpy(found.name, name, count); found.name[count] = 0;
      }
    }
  }
  const bool audio = esp_bt_gap_is_valid_cod(cod) &&
    (esp_bt_gap_get_cod_srvc(cod) & (ESP_BT_COD_SRVC_AUDIO | ESP_BT_COD_SRVC_RENDERING));
  // Some devices supply their name and service class in different discovery events.
  if (!audio && esp_bt_gap_is_valid_cod(cod) && esp_bt_gap_get_cod_major_dev(cod) != ESP_BT_COD_MAJOR_DEV_AV) return;
  if (!audio && !found.name[0]) return;
  portENTER_CRITICAL(&lock);
  size_t index = 0;
  while (index < deviceCount && memcmp(devices[index].address, found.address, 6)) ++index;
  if (index < 16) {
    if (!found.name[0] && index < deviceCount) memcpy(found.name, devices[index].name, sizeof(found.name));
    devices[index] = found;
    if (index == deviceCount) ++deviceCount;
  }
  portEXIT_CRITICAL(&lock);
}
bool isTarget(const uint8_t* address) {
  portENTER_CRITICAL(&lock);
  const bool match = memcmp(target.address, address, 6) == 0;
  portEXIT_CRITICAL(&lock);
  return match;
}
void gapCallback(esp_bt_gap_cb_event_t event, esp_bt_gap_cb_param_t* param) {
  if (event == ESP_BT_GAP_DISC_RES_EVT) recordDevice(param);
  else if (event == ESP_BT_GAP_DISC_STATE_CHANGED_EVT) {
    portENTER_CRITICAL(&lock);
    scanning = param->disc_st_chg.state == ESP_BT_GAP_DISCOVERY_STARTED;
    portEXIT_CRITICAL(&lock);
  } else if (event == ESP_BT_GAP_CFM_REQ_EVT) {
    esp_bt_gap_ssp_confirm_reply(param->cfm_req.bda, isTarget(param->cfm_req.bda));
  } else if (event == ESP_BT_GAP_PIN_REQ_EVT) {
    esp_bt_pin_code_t pin = {'0','0','0','0'};
    esp_bt_gap_pin_reply(param->pin_req.bda, isTarget(param->pin_req.bda), 4, pin);
  } else if (event == ESP_BT_GAP_AUTH_CMPL_EVT && param->auth_cmpl.stat != ESP_BT_STATUS_SUCCESS) {
    setError("Pairing failed. Put the speaker in pairing mode and try again.");
  }
}
void a2dpCallback(esp_a2d_cb_event_t event, esp_a2d_cb_param_t* param) {
  if (event == ESP_A2D_PROF_STATE_EVT) {
    portENTER_CRITICAL(&lock);
    ready = param->a2d_prof_stat.init_state == ESP_A2D_INIT_SUCCESS;
    portEXIT_CRITICAL(&lock);
  } else if (event == ESP_A2D_CONNECTION_STATE_EVT) {
    const auto state = param->conn_stat.state;
    portENTER_CRITICAL(&lock);
    connected = state == ESP_A2D_CONNECTION_STATE_CONNECTED;
    if (state == ESP_A2D_CONNECTION_STATE_DISCONNECTING) {
      if (!disconnecting) disconnectAt = millis();
      disconnecting = true;
    }
    if (connected) { rememberPeer = true; connectPending = false; disconnecting = false; errorMessage[0] = 0; }
    if (state == ESP_A2D_CONNECTION_STATE_DISCONNECTED) {
      if (connectPending && !disconnecting)
        snprintf(errorMessage, sizeof(errorMessage), "Could not connect. Put the speaker in pairing mode and scan again.");
      connectPending = false; disconnecting = false;
      audioRequested = false; mediaState = MediaState::Idle; ++audioVersion;
    }
    portEXIT_CRITICAL(&lock);
    Serial.printf("Bluetooth speaker connection state: %d\n", int(state));
  } else if (event == ESP_A2D_MEDIA_CTRL_ACK_EVT) {
    Serial.printf("Bluetooth audio command %d: status %d\n", int(param->media_ctrl_stat.cmd), int(param->media_ctrl_stat.status));
    if (param->media_ctrl_stat.status != ESP_A2D_MEDIA_CTRL_ACK_SUCCESS) {
      portENTER_CRITICAL(&lock); mediaState = MediaState::Idle; portEXIT_CRITICAL(&lock);
      setError("The speaker could not play the sound. Reconnect and try again."); return;
    }
    if (param->media_ctrl_stat.cmd == ESP_A2D_MEDIA_CTRL_CHECK_SRC_RDY) {
      portENTER_CRITICAL(&lock);
      const bool requested = audioRequested;
      mediaState = requested ? MediaState::Starting : MediaState::Idle;
      portEXIT_CRITICAL(&lock);
      if (requested && esp_a2d_media_ctrl(ESP_A2D_MEDIA_CTRL_START) != ESP_OK) {
        portENTER_CRITICAL(&lock); mediaState = MediaState::Idle; portEXIT_CRITICAL(&lock);
        setError("Could not start speaker audio. Reconnect and try again.");
      }
    } else if (param->media_ctrl_stat.cmd == ESP_A2D_MEDIA_CTRL_START) {
      portENTER_CRITICAL(&lock);
      mediaState = MediaState::Running;
      portEXIT_CRITICAL(&lock);
    } else if (param->media_ctrl_stat.cmd == ESP_A2D_MEDIA_CTRL_SUSPEND) {
      portENTER_CRITICAL(&lock); mediaState = MediaState::Idle; portEXIT_CRITICAL(&lock);
    }
  }
}
int32_t audioData(uint8_t* data, int32_t length) {
  if (!data || length <= 0) return 0;
  memset(data, 0, length);
  portENTER_CRITICAL(&lock);
  const bool running = audioRequested && mediaState == MediaState::Running;
  const uint32_t version = audioVersion;
  const AudioKind kind = audioKind;
  const uint8_t volume = testVolume;
  portEXIT_CRITICAL(&lock);
  if (!running) return length;
  // Only the A2DP task writes the capture window. Its consumer publishes
  // availability after the FFT, so neither task blocks the other.
  static uint32_t playingVersion = 0, position = 0;
  static unsigned decimation = 0, fill = 0;
  static int32_t sum = 0;
  static int16_t lastInput = 0;
  static bool nextIsInterpolated = true;
  if (version != playingVersion) {
    playingVersion = version;
    position = decimation = fill = 0; sum = 0;
    nextIsInterpolated = true; lastInput = 0;
  }
  int16_t input[64];
  uint32_t capturedInput = 0;
  const int frames = length / 4;
  for (int offset = 0; offset < frames;) {
    const int block = std::min(64, frames - offset);
    const size_t wanted = (block + (nextIsInterpolated ? 1 : 0)) / 2;
    size_t available = 0;
    if (kind == AudioKind::Line) {
      available = LineInput::read(input, wanted); capturedInput += available;
    } else if (kind == AudioKind::File) {
      portENTER_CRITICAL(&lock);
      if (fileActive && version == audioVersion) available = fileMusic.read(input, wanted);
      portEXIT_CRITICAL(&lock);
    }
    size_t cursor = 0;
    for (int i = 0; i < block; ++i) {
      int16_t sample = 0;
      if (kind == AudioKind::Line || kind == AudioKind::File) {
        if (nextIsInterpolated) {
          const int16_t next = cursor < available ? input[cursor++] : 0;
          sample = (int(lastInput) + next) / 2; lastInput = next;
        } else sample = lastInput;
        nextIsInterpolated = !nextIsInterpolated;
      } else if (kind == AudioKind::Demo) {
        sample = demo.output(position);
      } else if (position < TONE_SAMPLES) {
        const unsigned beat = position / SAMPLE_RATE, t = position % SAMPLE_RATE;
        const unsigned tones[] = {172, 990, 3200};
        const float envelope = std::min(1.0f, std::min(float(t), float(SAMPLE_RATE - t)) / 882);
        sample = int16_t(sinf(6.2831853f * tones[beat] * t / SAMPLE_RATE) * 6000 * envelope);
      }
      if (!windowReady.load(std::memory_order_acquire)) {
        sum += sample;
        if (++decimation == 4) {
          samples[fill++] = int16_t(sum / 4); decimation = 0; sum = 0;
          if (fill == AudioSpectrum::count) {
            fill = 0; capturedVersion = version; windowReady.store(true, std::memory_order_release);
          }
        }
      }
      const uint16_t scaled = uint16_t(int(sample) * volume / 100);
      const int index = (offset + i) * 4;
      data[index] = data[index + 2] = scaled & 255;
      data[index + 1] = data[index + 3] = scaled >> 8;
      ++position;
    }
    offset += block;
  }
  if (capturedInput) {
    portENTER_CRITICAL(&lock);
    if (version == audioVersion) lineSamples += capturedInput;
    portEXIT_CRITICAL(&lock);
  }
  if (kind == AudioKind::File) {
    portENTER_CRITICAL(&lock);
    if (audioVersion == version && fileMusic.played == fileMusic.total) audioRequested = false;
    portEXIT_CRITICAL(&lock);
  }
  if (kind == AudioKind::Demo || (kind == AudioKind::Tone && position >= TONE_SAMPLES + SAMPLE_RATE / 3)) {
    portENTER_CRITICAL(&lock);
    if (version == audioVersion) {
      if (kind == AudioKind::Demo) demoFrames = std::min(position, demo.outputFrames());
      if (kind == AudioKind::Tone || position >= demo.outputFrames() + SAMPLE_RATE / 3) audioRequested = false;
    }
    portEXIT_CRITICAL(&lock);
  }
  return length;
}
bool requestAudio(AudioKind kind) {
  if (previewRunning) return false;
  portENTER_CRITICAL(&lock);
  const bool available = connected && !disconnecting &&
    !audioRequested && mediaState == MediaState::Idle;
  if (available) {
    audioKind = kind; audioRequested = true; showSpectrum = true;
    if (kind == AudioKind::Line) lineSamples = 0;
    if (kind == AudioKind::Demo) demoFrames = 0;
    audioAt = millis(); ++audioVersion; errorMessage[0] = 0;
  }
  portEXIT_CRITICAL(&lock);
  return available;
}
bool initializeBluetooth() {
  if (enabled) return true;
  if (failed) return false;
  // IDF's Wi-Fi/BT coexistence requires modem sleep; WIFI_PS_NONE aborts
  // inside controller_enable(). Keep low-latency Wi-Fi until audio is used.
  if (!WiFi.setSleep(true)) {
    desiredScan = false;
    setError("Could not enable Wi-Fi/Bluetooth coexistence. Try scanning again.");
    return false;
  }
  // Classic audio only; release BLE's unused memory before enabling the controller.
  esp_bt_controller_config_t config = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
  config.mode = ESP_BT_MODE_CLASSIC_BT;
  config.bt_max_acl_conn = 1; // One audio speaker, rather than unused extra links.
  Serial.printf("Starting Bluetooth controller; free heap: %u bytes.\n", ESP.getFreeHeap());
  esp_err_t result = esp_bt_controller_init(&config);
  Serial.printf("Bluetooth controller init: %s\n", esp_err_to_name(result));
  if (result == ESP_OK) result = esp_bt_controller_enable(ESP_BT_MODE_CLASSIC_BT);
  Serial.printf("Bluetooth controller enable: %s\n", esp_err_to_name(result));
  if (result == ESP_OK) result = esp_bluedroid_init();
  Serial.printf("Bluetooth host init: %s\n", esp_err_to_name(result));
  if (result == ESP_OK) result = esp_bluedroid_enable();
  Serial.printf("Bluetooth host enable: %s\n", esp_err_to_name(result));
  if (result == ESP_OK) result = esp_bt_dev_set_device_name("Matrix Studio Audio");
  if (result == ESP_OK) result = esp_bt_gap_register_callback(gapCallback);
  if (result == ESP_OK) result = esp_a2d_register_callback(a2dpCallback);
  if (result == ESP_OK) result = esp_a2d_source_register_data_callback(audioData);
  if (result == ESP_OK) result = esp_a2d_source_init();
  if (result != ESP_OK) {
    if (esp_bluedroid_get_status() == ESP_BLUEDROID_STATUS_ENABLED) esp_bluedroid_disable();
    if (esp_bluedroid_get_status() == ESP_BLUEDROID_STATUS_INITIALIZED) esp_bluedroid_deinit();
    if (esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_ENABLED) esp_bt_controller_disable();
    if (esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_INITED) esp_bt_controller_deinit();
    failed = true; desiredScan = false;
    char message[128]; snprintf(message, sizeof(message), "Bluetooth could not start (%s). Restart the ESP32 and try again.", esp_err_to_name(result));
    setError(message); return false;
  }
  esp_bt_io_cap_t capability = ESP_BT_IO_CAP_NONE;
  esp_bt_gap_set_security_param(ESP_BT_SP_IOCAP_MODE, &capability, sizeof(capability));
  esp_bt_pin_code_t pin = {'0','0','0','0'};
  esp_bt_gap_set_pin(ESP_BT_PIN_TYPE_FIXED, 4, pin);
  esp_bt_gap_set_scan_mode(ESP_BT_NON_CONNECTABLE, ESP_BT_NON_DISCOVERABLE);
  enabled = true; startedAt = millis();
  Serial.printf("Bluetooth audio started; free heap: %u bytes.\n", ESP.getFreeHeap());
  return true;
}
bool startDemo() {
  if (!demo.durationMs() || previewRunning || turnOff || pending != Command::None || desiredScan) return false;
  portENTER_CRITICAL(&lock);
  const bool hasSpeaker = connected;
  const bool busy = audioRequested || mediaState != MediaState::Idle || disconnecting || connectPending || scanning;
  portEXIT_CRITICAL(&lock);
  if (busy) return false;
  if (hasSpeaker) {
    if (!requestAudio(AudioKind::Demo)) return false;
  } else {
    previewStarted = millis(); previewRunning = true;
    portENTER_CRITICAL(&lock);
    showSpectrum = true; ++audioVersion;
    portEXIT_CRITICAL(&lock);
  }
  ++demoId;
  return true;
}
bool setVisualMode(AudioVisualizer::Mode mode) {
  if (visualMode == mode) return true;
  if (preferences->putUChar("musicVisual", uint8_t(mode)) != 1) return false;
  visualMode = mode;
  return true;
}
String speakerStatus() {
  Device snapshot[16], peer; size_t count; bool isReady, isScanning, isConnected, isConnecting, isDisconnecting, isTesting, isPlaying;
  bool line, visual, bluetoothDemo;
  uint32_t frames, inputSamples;
  uint8_t volume; char message[128];
  portENTER_CRITICAL(&lock);
  memcpy(snapshot, devices, sizeof(devices)); peer = target; count = deviceCount;
  isReady = ready; isScanning = scanning; isConnected = connected; isConnecting = connectPending;
  isDisconnecting = disconnecting; volume = testVolume;
  isPlaying = audioRequested || mediaState != MediaState::Idle;
  isTesting = isPlaying && audioKind == AudioKind::Tone;
  line = isPlaying && audioKind == AudioKind::Line;
  bluetoothDemo = isPlaying && audioKind == AudioKind::Demo; frames = demoFrames;
  inputSamples = lineSamples;
  isPlaying |= previewRunning; visual = isPlaying && showSpectrum;
  memcpy(message, errorMessage, sizeof(message));
  portEXIT_CRITICAL(&lock);
  const char* state = failed ? "error" : !enabled && pending == Command::None ? "off" :
    turnOff ? "disconnecting" : !isReady ? "initializing" : isDisconnecting ? "disconnecting" : isConnected ? "connected" :
    isConnecting || pending == Command::Connect ? "connecting" : isScanning || desiredScan || pending == Command::Scan ? "scanning" : "idle";
  String out = "{\"state\":" + jsonString(state) + ",\"connected\":" + (isConnected ? "true" : "false");
  out.reserve(720 + 120 * count + (visualMode == AudioVisualizer::Mode::Waterfall ? 512 : 224));
  out += ",\"savedSpeaker\":" + jsonString(saved.name);
  out += ",\"relay\":"; out += phoneRelay.enabled ? "true" : "false";
  out += ",\"relayPaused\":"; out += phoneRelay.paused ? "true" : "false";
  out += ",\"lineSamples\":"; out += inputSamples;
  out += ",\"file\":"; out += fileActive ? "true" : "false";
  const uint32_t elapsed = previewRunning ? millis() - previewStarted : bluetoothDemo ? uint32_t(uint64_t(frames)*1000/SAMPLE_RATE) : 0;
  out += ",\"demoOutput\":" + jsonString(previewRunning ? "preview" : bluetoothDemo ? "bluetooth" : "");
  out += ",\"demoId\":" + String(demoId) + ",\"demoElapsedMs\":" + String(std::min(elapsed, demo.durationMs()));
  out += ",\"demoDurationMs\":" + String(demo.durationMs()) + ",\"visualizer\":" + jsonString(AudioVisualizer::name(visualMode));
  out += ",\"testing\":" + String(isTesting ? "true" : "false") + ",\"volume\":" + String(volume);
  out += ",\"playing\":" + String(isPlaying ? "true" : "false") + ",\"line\":" + String(line ? "true" : "false");
  out += ",\"spectrum\":" + String(visual ? "true" : "false") + ",\"bands\":[";
  for (unsigned i = 0; i < AudioSpectrum::bands; ++i) { if (i) out += ','; out += String(visuals.levels[i]); }
  out += "]";
  if (visualMode == AudioVisualizer::Mode::Waterfall) {
    out += ",\"history\":\"";
    for (unsigned y = 0; y < AudioVisualizer::height; ++y)
      for (unsigned b = 0; b < AudioVisualizer::bins; ++b)
        out += "0123456789abcdef"[visuals.heat(y,b)];
    out += '"';
  } else if (visualMode == AudioVisualizer::Mode::Scope) {
    out += ",\"waveform\":[";
    for (unsigned x = 0; x < AudioVisualizer::width; ++x) { if (x) out += ','; out += String(visuals.trace[x]); }
    out += ']';
  }
  out += ",\"name\":" + jsonString(peer.name) + ",\"address\":" + jsonString(addressString(peer.address));
  out += ",\"message\":" + jsonString(message) + ",\"devices\":[";
  for (size_t i = 0; i < count; ++i) {
    if (i) out += ',';
    out += "{\"name\":" + jsonString(snapshot[i].name[0] ? snapshot[i].name : "Bluetooth speaker");
    out += ",\"address\":" + jsonString(addressString(snapshot[i].address)) + ",\"rssi\":" + String(snapshot[i].rssi) + "}";
  }
  bool listed = false;
  for (size_t i = 0; i < count; ++i) listed |= !memcmp(snapshot[i].address, saved.address, 6);
  if (saved.name[0] && !listed) {
    if (count) out += ',';
    out += "{\"name\":" + jsonString(String(saved.name) + " (saved)") + ",\"address\":" +
           jsonString(addressString(saved.address)) + ",\"rssi\":-128}";
  }
  out += "]}";
  return out;
}
bool busyOperation() {
  portENTER_CRITICAL(&lock); const bool busy = connected || connectPending || disconnecting; portEXIT_CRITICAL(&lock);
  return busy || pending != Command::None;
}
} // namespace

bool speakerUsesRadio() { return enabled || desiredScan || pending == Command::Scan || pending == Command::Connect; }

void hideSpeakerSpectrum() {
  portENTER_CRITICAL(&lock); showSpectrum = false; portEXIT_CRITICAL(&lock);
  drewLast = false;
}
static void scanSpeakers() {
  if (!busyOperation() && !failed && !scanning) {
    portENTER_CRITICAL(&lock);
    deviceCount = 0; errorMessage[0] = 0;
    portEXIT_CRITICAL(&lock);
    pending = Command::Scan;
  }
}

bool drawSpeakerSpectrum(MatrixPanel_I2S_DMA& matrix, bool displayAvailable) {
  static uint32_t lastFrame = 0, previousVersion = 0;
  static bool wasActive = false;
  portENTER_CRITICAL(&lock);
  const bool active = previewRunning || (audioRequested && connected);
  const bool visible = active && showSpectrum && displayAvailable;
  const uint32_t version = audioVersion;
  portEXIT_CRITICAL(&lock);
  if (active != wasActive || version != previousVersion) visuals.clear();
  wasActive = active; previousVersion = version;
  if (!visible && drewLast && displayAvailable) { matrix.fillScreen(0); matrix.flipDMABuffer(); }
  drewLast = visible;
  if (millis() - lastFrame < 35) return visible;
  lastFrame = millis();
  uint8_t current[AudioSpectrum::bands] = {};
  const bool captured = windowReady.load(std::memory_order_acquire);
  if (active) {
    int16_t previewWindow[AudioSpectrum::count];
    const int16_t* window = nullptr;
    if (previewRunning) {
      demo.windowAt(millis()-previewStarted, previewWindow, AudioSpectrum::count);
      window = previewWindow;
    } else if (captured && capturedVersion == version) window = samples;
    if (window) {
      // This scratch space is needed only while the loop is computing an FFT.
      AudioSpectrum::Analyzer analyzer;
      analyzer.analyze(window, current);
    }
    visuals.advance(current, window);
  }
  if (captured) windowReady.store(false, std::memory_order_release);
  if (visible) {
    visuals.draw(matrix, visualMode);
    matrix.flipDMABuffer();
  }
  return visible;
}

void prepareSpeakerMemory() {
  // Recover unused BLE RAM before the panel allocates its DMA buffers. Bluetooth
  // Classic remains available; its controller is initialized only by Scan.
  // Referencing the Arduino HAL also links its btInUse() hook, so initArduino()
  // retains Classic Bluetooth memory instead of releasing all BT RAM at boot.
  if (!btStarted()) esp_bt_controller_mem_release(ESP_BT_MODE_BLE);
}

static bool selectSpeaker(const String& address) {
  if (busyOperation() || turnOff) return false;
  if (saved.name[0] && address.equalsIgnoreCase(addressString(saved.address))) {
    portENTER_CRITICAL(&lock); target = saved; errorMessage[0] = 0; portEXIT_CRITICAL(&lock);
    pending = Command::Connect;
    return true;
  }
  Device snapshot[16]; size_t count;
  portENTER_CRITICAL(&lock);
  count = deviceCount; memcpy(snapshot, devices, count * sizeof(Device));
  portEXIT_CRITICAL(&lock);
  for (size_t i = 0; i < count; ++i) {
    if (!address.equalsIgnoreCase(addressString(snapshot[i].address))) continue;
    portENTER_CRITICAL(&lock); target = snapshot[i]; errorMessage[0] = 0; portEXIT_CRITICAL(&lock);
    pending = Command::Connect;
    return true;
  }
  return false;
}

static void switchOff() { phoneRelay.pause(); turnOff = true; pending = Command::Disconnect; }

static bool startLine() {
  if (previewRunning) return false;
  portENTER_CRITICAL(&lock);
  const bool available = connected && !disconnecting && !audioRequested && mediaState == MediaState::Idle;
  portEXIT_CRITICAL(&lock);
  if (!available || !LineInput::start()) return false;
  lineOpen = true;
  if (requestAudio(AudioKind::Line)) return true;
  LineInput::stop(); lineOpen = false;
  return false;
}
static void stopAudio(bool pauseRelay = true) {
  if (pauseRelay) phoneRelay.pause();
  previewRunning = false;
  portENTER_CRITICAL(&lock);
  audioRequested = false; ++audioVersion;
  portEXIT_CRITICAL(&lock);
}

static bool fileNumber(const char* key, uint32_t& value) {
  const String field = web->arg(key);
  if (!field.length() || field.length() > 10) return false;
  uint64_t number = 0;
  for (char digit : field) {
    if (digit < '0' || digit > '9') return false;
    number = number * 10 + digit - '0';
  }
  if (number > UINT32_MAX) return false;
  value = uint32_t(number); return true;
}

static unsigned formatFileState(char* reply, size_t size) {
  portENTER_CRITICAL(&lock);
  const uint32_t next = fileMusic.received, played = fileMusic.played;
  const unsigned room = fileMusic.freeBlocks(), stalls = fileMusic.stalls;
  portEXIT_CRITICAL(&lock);
  char meter[AudioVisualizer::width + 1];
  const bool scope = visualMode == AudioVisualizer::Mode::Scope;
  const unsigned count = scope ? AudioVisualizer::width : AudioSpectrum::bands;
  for (unsigned i = 0; i < count; ++i) meter[i] = '0' + (scope ? visuals.trace[i] : visuals.levels[i]);
  meter[count] = 0;
  return snprintf(reply, size,
    "{\"id\":%u,\"next\":%u,\"free\":%u,\"played\":%u,\"total\":%u,\"stalls\":%u,\"port\":8081,\"cancelled\":%s,\"visualizer\":\"%s\",\"meter\":\"%s\"}",
    fileId, next, room, played, fileMusic.total, stalls, fileCancelled ? "true" : "false",
    AudioVisualizer::name(visualMode), meter);
}

static void sendFileState() {
  char reply[256]; formatFileState(reply, sizeof(reply));
  sendJSON(200, reply);
}

// Acknowledge each portion only after it is in the playback ring. Keeping
// the same socket limits the RAM needed by Wi-Fi while Bluetooth is active.
class PhoneFileUpload {
  WiFiServer listener{8081, 1};
  WiFiClient client;
  IPAddress owner;
  String origin;
  char line[560]; // Reused for the response once the request headers are read.
  uint8_t input[512];
  unsigned inputAt = 0, inputEnd = 0, replyAt = 0, replyEnd = 0;
  unsigned length = 0, headerBytes = 0, headerReply = 0, partial = 0;
  uint32_t remaining = 0, touched = 0;
  bool reading = false, body = false, first = false, pathOK = false;
  bool lengthOK = false, originOK = false, preflight = false, truncated = false, wantsContinue = false, keep = false;

  void closeClient() { client.stop(); reading = false; }
  void nextRequest() {
    first = originOK = keep = true;
    body = lengthOK = pathOK = truncated = preflight = wantsContinue = false;
    length = headerBytes = headerReply = partial = replyAt = replyEnd = 0;
    remaining = 0; touched = millis();
  }
  int receive(void* data, unsigned limit) {
    const int n = ::recv(client.fd(), data, limit, MSG_DONTWAIT);
    if (!n || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != ENOBUFS && errno != ENOMEM))
      closeClient();
    return n;
  }
  void reply(unsigned status) {
    const char* phrase = status == 200 ? "OK" : status == 204 ? "No Content" : "Conflict";
    char state[256] = {};
    const unsigned size = status == 200 ? formatFileState(state, sizeof(state)) : 0;
    if (status == 409) keep = false;
    const int n = snprintf(line, sizeof(line),
      "HTTP/1.1 %u %s\r\nConnection: %s\r\nContent-Length: %u\r\n"
      "Access-Control-Allow-Origin: %s\r\nAccess-Control-Allow-Methods: POST, OPTIONS\r\n"
      "Access-Control-Allow-Headers: Content-Type\r\nAccess-Control-Allow-Private-Network: true\r\n\r\n%s",
      status, phrase, keep ? "keep-alive" : "close", size, origin.c_str(), state);
    if (n <= 0 || size_t(n) >= sizeof(line)) { closeClient(); return; }
    replyAt = 0; replyEnd = n;
  }
  void writeReply() {
    const int n = ::send(client.fd(), line + replyAt, replyEnd - replyAt, MSG_DONTWAIT);
    if (n > 0) { replyAt += n; touched = millis(); }
    else if (!n || (errno != EAGAIN && errno != EWOULDBLOCK && errno != ENOBUFS && errno != ENOMEM)) {
      closeClient(); return;
    }
    if (replyAt == replyEnd) {
      if (keep) nextRequest(); else closeClient();
    }
  }
  void parseLine() {
    line[length] = 0;
    if (first) {
      char expected[96];
      preflight = strncmp(line, "OPTIONS ", 8) == 0;
      snprintf(expected, sizeof(expected), "%s /file/%u/%u HTTP/1.1",
               preflight ? "OPTIONS" : "POST", fileId, fileMusic.received);
      pathOK = !truncated && strcmp(line, expected) == 0; first = false;
    } else if (!length && !truncated) {
      if (!pathOK || !originOK || (!preflight && !lengthOK)) headerReply = 409;
      else if (preflight) headerReply = 204;
      else {
        body = true; filePacketAt = millis();
        if (!fileMusic.received) Serial.printf("Phone file upload of %u blocks.\n", fileMusic.blocks);
      }
    } else if (strncasecmp(line, "Origin:", 7) == 0) {
      const char* value = line + 7; while (*value == ' ') ++value;
      originOK = !truncated && origin.equalsIgnoreCase(value);
    } else if (strncasecmp(line, "Content-Length:", 15) == 0) {
      const char* value = line + 15; while (*value == ' ') ++value;
      char* end = nullptr; const unsigned long count = strtoul(value, &end, 10);
      lengthOK = !truncated && *value >= '0' && *value <= '9' && !*end && count &&
                 count % PhoneMusic::blockBytes == 0 &&
                 count / PhoneMusic::blockBytes <= fileMusic.blocks - fileMusic.received;
      if (lengthOK) remaining = count;
    } else if (strncasecmp(line, "Connection:", 11) == 0) {
      const char* value = line + 11; while (*value == ' ') ++value;
      if (strcasecmp(value, "close") == 0) keep = false;
    } else if (strncasecmp(line, "Expect:", 7) == 0) {
      const char* value = line + 7; while (*value == ' ') ++value;
      wantsContinue = !truncated && strcasecmp(value, "100-continue") == 0;
    }
    length = 0; truncated = false;
  }
public:
  bool start(IPAddress peer, const String& host) {
    owner = peer; origin = "http://" + host;
    if (origin.endsWith(":80")) origin.remove(origin.length()-3);
    if (origin.length() > 125) return false;
    listener.begin(); return bool(listener);
  }
  void stop() { closeClient(); listener.end(); }
  void tick() {
    if (!reading || (first && !headerBytes && inputAt == inputEnd && millis() - touched > 250)) {
      WiFiClient pending = listener.available();
      if (pending.fd() >= 0 && pending.remoteIP() == owner) {
        closeClient(); client = pending; client.setNoDelay(true);
        reading = true; inputAt = inputEnd = 0; nextRequest();
      }
    }
    if (!reading) return;
    if (millis() - touched > 5000) { closeClient(); return; }
    if (replyEnd) { writeReply(); return; }
    if (inputAt == inputEnd) {
      const int n = receive(input, body ? std::min<unsigned>(sizeof(input), remaining) : sizeof(input));
      if (n <= 0) return;
      inputAt = 0; inputEnd = n; touched = millis();
    }
    if (!body) {
      while (inputAt < inputEnd && !headerReply && !body) {
        const char ch = input[inputAt++];
        if (++headerBytes > 12288) { closeClient(); return; }
        if (ch == '\n') parseLine();
        else if (ch != '\r') {
          if (length + 1u < sizeof(line)) line[length++] = ch; else truncated = true;
        }
      }
      if (headerReply) { reply(headerReply); return; }
      if (body && wantsContinue) client.print("HTTP/1.1 100 Continue\r\n\r\n");
      if (!body || inputAt == inputEnd) return;
    }
    portENTER_CRITICAL(&lock);
    const unsigned space = fileMusic.freeBlocks() * PhoneMusic::blockBytes - partial;
    portEXIT_CRITICAL(&lock);
    if (!space) { touched = millis(); return; }
    const unsigned n = std::min<unsigned>(inputEnd - inputAt, std::min<uint32_t>(remaining, space));
    fileMusic.stage(fileMusic.received, partial, input + inputAt, n);
    inputAt += n;
    partial += n;
    portENTER_CRITICAL(&lock);
    fileMusic.commit(partial / PhoneMusic::blockBytes);
    portEXIT_CRITICAL(&lock);
    partial %= PhoneMusic::blockBytes; remaining -= n; touched = filePacketAt = millis();
    if (!remaining) reply(200);
  }
} fileUpload;

static void startFile() {
  if (!requireControlRequest()) return;
  uint32_t id, samples;
  if (!fileNumber("id", id) || !id || !fileNumber("samples", samples) || !samples) {
    sendJSON(400, "{\"error\":\"Invalid audio file session or length.\"}"); return;
  }
  if (id == fileId) {
    if (fileMusic.total == samples) sendFileState();
    else sendJSON(409, "{\"error\":\"A different file owns this session.\"}");
    return;
  }
  if (fileActive || !connected || turnOff || previewRunning || audioRequested || mediaState != MediaState::Idle) {
    sendJSON(409, "{\"error\":\"Connect a speaker and stop the current audio first.\"}"); return;
  }
  if (!fileUpload.start(web->client().remoteIP(), web->hostHeader())) {
    sendJSON(503, "{\"error\":\"Could not open the Wi-Fi file input. Try again.\"}"); return;
  }
  portENTER_CRITICAL(&lock);
  fileMusic.begin(fileWords, fileCapacity, samples); fileActive = true;
  portEXIT_CRITICAL(&lock);
  fileId = id; fileCancelled = false; filePacketAt = millis();
  if (!requestAudio(AudioKind::File)) {
    fileCancelled = true; fileActive = false; fileUpload.stop();
    sendJSON(409, "{\"error\":\"The speaker is busy.\"}"); return;
  }
  sendFileState();
}

static void updateFile() {
  if (!fileActive) return;
  fileUpload.tick();
  portENTER_CRITICAL(&lock);
  const bool finished = fileMusic.played == fileMusic.total;
  const bool abandoned = !finished && fileMusic.received < fileMusic.blocks && millis() - filePacketAt > 15000;
  const bool release = finished || abandoned || !connected || !audioRequested;
  if (release) {
    fileCancelled = !finished;
    fileActive = false;
    if (abandoned) { audioRequested = false; ++audioVersion; }
  }
  portEXIT_CRITICAL(&lock);
  if (release) {
    fileUpload.stop();
    Serial.printf("Phone file %s at %u/%u samples, %u/%u blocks, %u buffer waits.\n",
                  finished ? "finished" : abandoned ? "timed out" : !connected ? "speaker disconnected" : "stopped",
                  fileMusic.played, fileMusic.total, fileMusic.received, fileMusic.blocks, fileMusic.stalls);
  }
}

static bool setPhoneRelay(bool on) {
  if (on && !saved.name[0]) return false;
  if (on == phoneRelay.enabled && !phoneRelay.paused) return true;
  if (on != phoneRelay.enabled &&
      preferences->putUChar("phoneRelay", on ? testVolume : RELAY_OFF) != 1) return false;
  if (!on && lineOpen) stopAudio(false);
  phoneRelay.configure(on, millis());
  return true;
}

static bool setSpeakerVolume(uint8_t volume) {
  if (phoneRelay.enabled && testVolume != volume &&
      preferences->putUChar("phoneRelay", volume) != 1) return false;
  portENTER_CRITICAL(&lock); testVolume = volume; portEXIT_CRITICAL(&lock);
  return true;
}

static void updatePhoneRelay() {
  if (!phoneRelay.enabled || phoneRelay.paused) return;
  portENTER_CRITICAL(&lock);
  const bool linked = connected;
  const bool occupied = scanning || connectPending || disconnecting || audioRequested || mediaState != MediaState::Idle;
  portEXIT_CRITICAL(&lock);
  const bool busy = occupied || previewRunning || lineOpen || pending != Command::None ||
                    desiredScan || turnOff || failed;
  const auto action = phoneRelay.next(millis(), linked, busy);
  if (action == PhoneAudioRelay::Action::Connect) selectSpeaker(addressString(saved.address));
  else if (action == PhoneAudioRelay::Action::StartLine && !startLine())
    setError("Phone relay could not start line input. Retrying.");
}

void handleSpeakerSerial(char command) {
  if (command == 'B') scanSpeakers();
  else if (command == '?') {
    Serial.print("[Speaker] ");
    Serial.println(speakerStatus());
  }
  else if (command >= '0' && command <= '9') {
    const unsigned index = command - '0';
    Device device{};
    portENTER_CRITICAL(&lock);
    const bool found = index < deviceCount;
    if (found) device = devices[index];
    portEXIT_CRITICAL(&lock);
    if (found) selectSpeaker(addressString(device.address));
  } else if (command == 't') requestAudio(AudioKind::Tone);
  else if (command == 'j') Serial.println(startDemo() ? "Demo started." : "Demo unavailable.");
  else if (command == 'v') {
    const auto next = AudioVisualizer::Mode((unsigned(visualMode) + 1) % 4);
    if (setVisualMode(next)) Serial.printf("LED visualizer: %s\n", AudioVisualizer::name(next));
  }
  else if (command == 'd') switchOff();
  else if (command == 'r' && saved.name[0]) selectSpeaker(addressString(saved.address));
  else if (command == 'R' || command == 'O') {
    Serial.println(setPhoneRelay(command == 'R') ? "Phone relay setting applied." : "Could not save phone relay setting.");
  }
  else if (command == 'i') Serial.println(startLine() ? "Line input started." : "Line input unavailable.");
  else if (command == 'x') stopAudio();
  else if (command == 'm') setSpeakerVolume(testVolume ? 0 : 25);
  else if (command == '+' || command == '-')
    setSpeakerVolume(std::max(0, std::min(100, int(testVolume) + (command == '+' ? 1 : -1))));
}

void registerSpeakerRoutes(WebServer& server, Preferences& settings) {
  web = &server; preferences = &settings;
  if (settings.isKey("speaker") && settings.getBytesLength("speaker") == sizeof(Device))
    settings.getBytes("speaker", &saved, sizeof(saved));
  saved.name[sizeof(saved.name)-1] = 0;
  const uint8_t relayVolume = settings.getUChar("phoneRelay", RELAY_OFF);
  if (relayVolume <= 100 && saved.name[0]) {
    testVolume = relayVolume;
    phoneRelay.configure(true, millis(), 4000);
  }
  const uint8_t mode = settings.getUChar("musicVisual", 0);
  if (mode <= uint8_t(AudioVisualizer::Mode::Scope)) visualMode = AudioVisualizer::Mode(mode);
  server.on("/demo/summer-park.wav", HTTP_GET, []() {
    web->sendHeader("Cache-Control", "public, max-age=86400");
    sendPanelAsset(reinterpret_cast<const char*>(demoWav), uintptr_t(demoWavEnd)-uintptr_t(demoWav), "audio/wav", "demo WAV");
  });
  server.on("/api/speaker", HTTP_GET, [](){sendJSON(200, speakerStatus());});
  server.on("/api/speaker/file/start", HTTP_POST, startFile);
  server.on("/api/speaker/file", HTTP_GET, []() {
    uint32_t id;
    if (!fileNumber("id", id) || !id || id != fileId) { sendJSON(409, "{\"error\":\"The file session has changed.\"}"); return; }
    sendFileState();
  });
  server.on("/api/speaker/file/stop", HTTP_POST, []() {
    if (!requireControlRequest()) return;
    uint32_t id;
    if (!fileNumber("id", id) || !id || id != fileId) { sendJSON(409, "{\"error\":\"The file session has changed.\"}"); return; }
    if (fileActive) { stopAudio(); updateFile(); }
    sendFileState();
  });
  server.on("/api/speaker/relay", HTTP_POST, []() {
    if (!requireControlRequest()) return;
    const String value = web->arg("enabled");
    if (value != "0" && value != "1") { sendJSON(400, "{\"error\":\"Set enabled to 0 or 1.\"}"); return; }
    if (value == "1" && !saved.name[0]) { sendJSON(409, "{\"error\":\"Connect the output speaker once to save it.\"}"); return; }
    if (!setPhoneRelay(value == "1")) { sendJSON(503, "{\"error\":\"Could not save the phone relay setting.\"}"); return; }
    sendJSON(200, speakerStatus());
  });
  server.on("/api/speaker/demo", HTTP_POST, []() {
    if (!requireControlRequest()) return;
    if (!startDemo()) { sendJSON(409, "{\"error\":\"Finish the current audio or speaker connection, then try the demo again.\"}"); return; }
    sendJSON(202, speakerStatus());
  });
  server.on("/api/speaker/visualizer", HTTP_POST, []() {
    if (!requireControlRequest()) return;
    AudioVisualizer::Mode mode;
    if (!AudioVisualizer::parse(web->arg("mode").c_str(), mode)) { sendJSON(400, "{\"error\":\"Unknown LED display.\"}"); return; }
    if (!setVisualMode(mode)) { sendJSON(503, "{\"error\":\"Could not save the LED display.\"}"); return; }
    sendJSON(200, speakerStatus());
  });
  server.on("/api/speaker/scan", HTTP_POST, []() {
    if (!requireControlRequest()) return;
    if (busyOperation() || turnOff || scanning || desiredScan) { sendJSON(409, "{\"error\":\"Wait for Bluetooth or disconnect the current speaker before scanning.\"}"); return; }
    if (failed) { sendJSON(503, "{\"error\":\"Restart the ESP32 to retry Bluetooth initialization.\"}"); return; }
    portENTER_CRITICAL(&lock); deviceCount = 0; errorMessage[0] = 0; portEXIT_CRITICAL(&lock);
    pending = Command::Scan;
    sendJSON(202, "{\"ok\":true,\"message\":\"Scanning for speakers. Keep the speaker in pairing mode.\"}");
  });
  server.on("/api/speaker/connect", HTTP_POST, []() {
    if (!requireControlRequest()) return;
    if (busyOperation() || turnOff) { sendJSON(409, "{\"error\":\"A speaker connection is already active.\"}"); return; }
    if (!selectSpeaker(web->arg("address"))) { sendJSON(400, "{\"error\":\"Choose a speaker from the scan results.\"}"); return; }
    sendJSON(202, "{\"ok\":true,\"message\":\"Connecting to the selected speaker…\"}");
  });
  server.on("/api/speaker/disconnect", HTTP_POST, []() {
    if (!requireControlRequest()) return;
    switchOff();
    sendJSON(202, "{\"ok\":true,\"message\":\"Stopping speaker connection…\"}");
  });
  server.on("/api/speaker/test", HTTP_POST, []() {
    if (!requireControlRequest()) return;
    const bool available = requestAudio(AudioKind::Tone);
    if (!available) { sendJSON(409, "{\"error\":\"Connect a speaker and wait for the current test to finish.\"}"); return; }
    sendJSON(202, "{\"ok\":true,\"message\":\"Playing a short test sound.\"}");
  });
  server.on("/api/speaker/line", HTTP_POST, []() {
    if (!requireControlRequest()) return;
    if (!startLine()) { sendJSON(409, "{\"error\":\"Check the speaker connection, stop current audio and retry the line input.\"}"); return; }
    sendJSON(202, "{\"ok\":true,\"message\":\"Streaming line input to the speaker.\"}");
  });
  server.on("/api/speaker/stop", HTTP_POST, []() {
    if (!requireControlRequest()) return;
    if (web->hasArg("demoId")) {
      portENTER_CRITICAL(&lock);
      const bool playingDemo = previewRunning || (audioKind == AudioKind::Demo && (audioRequested || mediaState != MediaState::Idle));
      portEXIT_CRITICAL(&lock);
      if (!playingDemo || web->arg("demoId") != String(demoId)) { sendJSON(409, "{\"error\":\"The demo session has changed.\"}"); return; }
    }
    stopAudio(!web->hasArg("demoId"));
    sendJSON(200, "{\"ok\":true}");
  });
  server.on("/api/speaker/spectrum", HTTP_POST, []() {
    if (!requireControlRequest()) return;
    const bool show = web->arg("show") == "1";
    portENTER_CRITICAL(&lock); showSpectrum = show; portEXIT_CRITICAL(&lock);
    sendJSON(200, "{\"ok\":true}");
  });
  server.on("/api/speaker/volume", HTTP_POST, []() {
    if (!requireControlRequest()) return;
    const String value = web->arg("value");
    bool valid = value.length() > 0 && value.length() <= 3;
    for (size_t i = 0; i < value.length(); ++i) valid &= isDigit(value[i]);
    const int volume = value.toInt();
    if (!valid || volume > 100) { sendJSON(400, "{\"error\":\"Speaker audio volume must be 0–100.\"}"); return; }
    if (!setSpeakerVolume(uint8_t(volume))) { sendJSON(503, "{\"error\":\"Could not save the relay output level.\"}"); return; }
    sendJSON(200, "{\"ok\":true}");
  });
}

void updateBluetoothSpeaker() {
  updateFile();
  if (previewRunning && millis() - previewStarted >= demo.durationMs()) previewRunning = false;
  portENTER_CRITICAL(&lock);
  const bool save = rememberPeer; rememberPeer = false;
  Device peer = target;
  portEXIT_CRITICAL(&lock);
  if (save && memcmp(peer.address, saved.address, 6)) {
    if (!peer.name[0]) snprintf(peer.name, sizeof(peer.name), "Bluetooth speaker");
    if (preferences->putBytes("speaker", &peer, sizeof(peer)) == sizeof(peer)) saved = peer;
  }
  if (lineOpen) {
    portENTER_CRITICAL(&lock);
    const bool stillNeeded = connected && audioRequested && audioKind == AudioKind::Line;
    portEXIT_CRITICAL(&lock);
    if (!stillNeeded) { LineInput::stop(); lineOpen = false; }
  }
  updatePhoneRelay();
  static uint32_t memoryLogAt = 0;
  if (enabled && millis() - memoryLogAt >= 10000) {
    memoryLogAt = millis();
    Serial.printf("Audio heap: free=%u, largest=%u, internal=%u\n", ESP.getFreeHeap(),
                  heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
                  heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
  }
  if (pending == Command::Scan) {
    if (liveNetworkBusy()) return;
    pending = Command::None; desiredScan = true;
    initializeBluetooth();
  } else if (pending == Command::Connect) {
    if (!enabled) {
      if (liveNetworkBusy()) return;
      if (!initializeBluetooth()) { pending = Command::None; return; }
    }
    pending = Command::None; desiredScan = false;
    portENTER_CRITICAL(&lock); connectPending = true; portEXIT_CRITICAL(&lock);
    connectAt = millis();
    if (scanning) esp_bt_gap_cancel_discovery();
  } else if (pending == Command::Disconnect) {
    pending = Command::None; desiredScan = false;
    portENTER_CRITICAL(&lock);
    const bool wasActive = connected || connectPending;
    connectPending = false; disconnecting = wasActive; audioRequested = false; ++audioVersion;
    portEXIT_CRITICAL(&lock);
    if (scanning) esp_bt_gap_cancel_discovery();
    if (wasActive) {
      disconnectAt = millis();
      if (esp_a2d_source_disconnect(target.address) != ESP_OK) {
        portENTER_CRITICAL(&lock); disconnecting = false; portEXIT_CRITICAL(&lock);
      }
    }
  }
  if (!enabled) { turnOff = false; return; }
  portENTER_CRITICAL(&lock);
  const bool isReady = ready, isScanning = scanning, isConnected = connected;
  const bool isConnecting = connectPending, isDisconnecting = disconnecting;
  const MediaState stage = mediaState;
  const bool requested = audioRequested;
  const uint32_t audioAge = millis() - audioAt;
  const bool audioExpired = requested &&
    (((audioKind == AudioKind::Tone || stage != MediaState::Running) && audioAge > 15000) ||
     (audioKind == AudioKind::Demo && audioAge > demo.durationMs() + 15000));
  const bool abandonedStart = !requested && audioAge > 15000 &&
    (stage == MediaState::Checking || stage == MediaState::Starting);
  const bool suspendExpired = stage == MediaState::Suspending && millis() - suspendAt > 15000;
  portEXIT_CRITICAL(&lock);
  if (turnOff && !isConnected && !isConnecting && !isDisconnecting && !isScanning) {
    if (!profileStopping) {
      if (!isReady) return;
      profileStopping = esp_a2d_source_deinit() == ESP_OK;
    } else if (!isReady) {
      esp_bluedroid_disable();
      esp_bluedroid_deinit();
      esp_bt_controller_disable();
      esp_bt_controller_deinit();
      enabled = false; turnOff = false; profileStopping = false; desiredScan = false;
      WiFi.setSleep(false);
      Serial.println("Bluetooth off; online services resumed.");
    }
    return;
  }
  if (!isReady) {
    if (millis() - startedAt > 10000 && !failed) { failed = true; desiredScan = false; setError("Bluetooth audio initialization timed out. Restart the ESP32."); }
    return;
  }
  if (desiredScan && !isScanning) {
    desiredScan = false;
    // A previously paired speaker may no longer advertise itself in discovery.
    esp_bd_addr_t bonds[8]; int count = std::min(8, esp_bt_gap_get_bond_device_num());
    if (count > 0 && esp_bt_gap_get_bond_device_list(&count, bonds) == ESP_OK) {
      portENTER_CRITICAL(&lock);
      for (int i = 0; i < count && deviceCount < 16; ++i) {
        Device& d = devices[deviceCount++]; memcpy(d.address, bonds[i], 6); d.rssi = -127;
        snprintf(d.name, sizeof(d.name), "%s", saved.name[0] && !memcmp(saved.address,bonds[i],6) ? saved.name : "Paired speaker");
      }
      portEXIT_CRITICAL(&lock);
    }
    const esp_err_t result = esp_bt_gap_start_discovery(ESP_BT_INQ_MODE_GENERAL_INQUIRY, 10, 0);
    if (result != ESP_OK) setError("Could not scan for speakers. Try again.");
  }
  if (isConnecting && !isConnected && !isScanning && connectAt) {
    const esp_err_t result = esp_a2d_source_connect(target.address);
    connectAt = 0;
    if (result != ESP_OK) {
      portENTER_CRITICAL(&lock); connectPending = false; portEXIT_CRITICAL(&lock);
      setError("Could not start the speaker connection. Scan again.");
    } else startedAt = millis();
  }
  if (isConnecting && !connectAt && millis() - startedAt > 30000) {
    portENTER_CRITICAL(&lock); connectPending = false; portEXIT_CRITICAL(&lock);
    esp_a2d_source_disconnect(target.address);
    setError("Connection timed out. Put the speaker in pairing mode and try again.");
  }
  if (isDisconnecting && millis() - disconnectAt > 10000) {
    portENTER_CRITICAL(&lock); disconnecting = false; portEXIT_CRITICAL(&lock);
    setError("The speaker did not confirm disconnection. Restart the ESP32 if needed.");
  }
  if (audioExpired || suspendExpired || abandonedStart) {
    portENTER_CRITICAL(&lock);
    if (mediaState == stage && stage != MediaState::Running) mediaState = MediaState::Idle;
    portEXIT_CRITICAL(&lock);
    if (!abandonedStart) setError("Speaker audio timed out. Try playing it again.");
  }
  if (stage == MediaState::Idle && requested && !audioExpired) {
    portENTER_CRITICAL(&lock); mediaState = MediaState::Checking; portEXIT_CRITICAL(&lock);
    if (esp_a2d_media_ctrl(ESP_A2D_MEDIA_CTRL_CHECK_SRC_RDY) != ESP_OK) {
      portENTER_CRITICAL(&lock); mediaState = MediaState::Idle; portEXIT_CRITICAL(&lock);
      setError("Could not prepare speaker audio. Reconnect and try again.");
    }
  } else if (stage == MediaState::Running && (!requested || audioExpired)) {
    portENTER_CRITICAL(&lock); mediaState = MediaState::Suspending; suspendAt = millis(); portEXIT_CRITICAL(&lock);
    if (esp_a2d_media_ctrl(ESP_A2D_MEDIA_CTRL_SUSPEND) != ESP_OK) {
      portENTER_CRITICAL(&lock); mediaState = MediaState::Idle; portEXIT_CRITICAL(&lock);
      setError("Could not stop speaker audio. Reconnect and try again.");
    } else Serial.println("Bluetooth sound completed or stopped.");
  }
}
