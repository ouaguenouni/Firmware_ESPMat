#include <Arduino.h>
#include <ArduinoJson.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>
#include <esp_http_client.h>
#include <esp_ota_ops.h>
#ifndef ESPMAT_RECOVERY_APP
#include <esp_bt.h>
#endif
#include <mbedtls/sha256.h>
#include "FirmwareVersion.h"
#include "MaintenancePlan.h"
#include "UpdateMaintenance.h"
#include "WiFiMemory.h"
#include "StandbyPanel.h"
#include "StandbyWebImage.h"
#include <memory>
#include <new>

// WiFiClientSecure shadows the IDF header with Arduino's custom-bundle variant.
// Use the IDF entry point linked to the framework's built-in root CA bundle.
extern "C" esp_err_t esp_crt_bundle_attach(void* config);

namespace UpdateMaintenance {
void serveCard(WebServer& http){
  http.sendHeader("Cache-Control","no-store");
  http.send_P(200,"image/png",reinterpret_cast<const char*>(Standby::webImage),sizeof(Standby::webImage));
}
namespace {
#ifdef ESPMAT_RECOVERY_APP
constexpr bool preparing=false;
#else
constexpr bool preparing=true;
#endif
constexpr char releases[] = "https://github.com/ouaguenouni/Firmware_ESPMat/releases/";
WebServer* http=nullptr;
StandbyPanel screen;
Standby::Stage stage=Standby::Stage::wifi;
String nextRadio;
Preferences prefs;
const esp_partition_t* destination=nullptr;
String requested, message, failure;
unsigned progress = 0;
bool connectedServices = false;
uint32_t started, nextAttempt;
char hostname[24];

void report(Standby::Stage state,const String& text) {
  stage=state;screen.show(stage,progress);message = text;
  Serial.println("[Firmware] " + text);
}

bool retryable = false;
bool fail(const String& text, bool canRetry = false) {
  failure = text;
  retryable = canRetry;
  return false;
}

bool trustedURL(const String& url) {
  return url.startsWith("https://github.com/") ||
         url.startsWith("https://release-assets.githubusercontent.com/") ||
         url.startsWith("https://objects.githubusercontent.com/");
}

class Download {
  esp_http_client_handle_t client = nullptr;
  String location, contentRange;
  static esp_err_t header(esp_http_client_event_t* event) {
    if (event->event_id != HTTP_EVENT_ON_HEADER) return ESP_OK;
    auto* self = static_cast<Download*>(event->user_data);
    if (!strcasecmp(event->header_key, "Location")) self->location = event->header_value;
    if (!strcasecmp(event->header_key, "Content-Range")) self->contentRange = event->header_value;
    return ESP_OK;
  }
 public:
  int length = 0;
  ~Download() { close(); }
  void close() {
    if (client) { esp_http_client_cleanup(client); client = nullptr; }
  }
  bool open(String url, size_t offset = 0, size_t total = 0) {
    for (unsigned hop = 0; hop <= 4; ++hop) {
      if (!trustedURL(url)) return fail("Adresse de téléchargement refusée.");
      close();
      location = ""; contentRange = ""; length = 0;
      esp_http_client_config_t cfg = {};
      cfg.url = url.c_str();
      cfg.timeout_ms = 12000;
      cfg.disable_auto_redirect = true;
      cfg.crt_bundle_attach = esp_crt_bundle_attach;
      cfg.user_agent = "Firmware-ESPMat/1";
      cfg.event_handler = header;
      cfg.user_data = this;
      cfg.buffer_size = 4096;
      cfg.buffer_size_tx = 3072; // Signed GitHub asset URLs can exceed 1 KiB.
      client = esp_http_client_init(&cfg);
      if (!client) return fail("Mémoire insuffisante pour la connexion HTTPS.");
      esp_http_client_set_header(client, "Accept-Encoding", "identity");
      if (offset) {
        const String range = "bytes=" + String(offset) + "-";
        esp_http_client_set_header(client, "Range", range.c_str());
      }
      if (esp_http_client_open(client, 0) != ESP_OK) return fail("Connexion sécurisée à GitHub interrompue.", true);
      length = esp_http_client_fetch_headers(client);
      const int status = esp_http_client_get_status_code(client);
      if (length < 0 || status <= 0) {
        Serial.printf("[OTA] %s : en-tête interrompu (statut %d, errno %d, signal %d dBm, mémoire %u).\n",
                      url.substring(8, url.indexOf('/', 8)).c_str(), status, esp_http_client_get_errno(client),
                      WiFi.RSSI(), ESP.getFreeHeap());
        return fail("La connexion à GitHub a été interrompue avant sa réponse.", true);
      }
      if (status == 200 || status == 206) {
        if (offset ? status != 206 || !MaintenancePlan::matchesSuffix(contentRange.c_str(), offset, total)
                   : status != 200)
          return fail("GitHub a renvoyé une plage d’octets différente de celle demandée.");
        if (total && length && size_t(length) != total - offset)
          return fail("Taille du fichier GitHub incorrecte.");
        return true;
      }
      if (status != 301 && status != 302 && status != 303 && status != 307 && status != 308) {
        return fail("GitHub a répondu HTTP " + String(status) + ".", status == 408 || status == 429 || status >= 500);
      }
      if (location.startsWith("/") && !location.startsWith("//"))
        location = url.substring(0, url.indexOf('/', 8)) + location;
      url = location;
    }
    return fail("Trop de redirections GitHub.");
  }
  int read(void* data, int size) { return esp_http_client_read(client, static_cast<char*>(data), size); }
  bool complete() const { return esp_http_client_is_complete_data_received(client); }
};

struct Release { String version, sha; size_t size = 0; };

bool readManifest(Release& out) {
  uint32_t number;
  if (requested.length() && !parseUpdateVersion(requested.c_str(), number)) return fail("Version demandée invalide.");
  const String prefix = requested.isEmpty() ? "latest/download/" : "download/v" + requested + "/";
  Download file;
  if (!file.open(String(releases) + prefix + "manifest.json")) return false;
  char raw[768];
  int count = 0;
  if (file.length >= int(sizeof(raw))) return fail("Manifeste trop volumineux.");
  const int limit = file.length ? file.length : sizeof(raw);
  while (count < limit) {
    const int n = file.read(raw + count, limit - count);
    if (n < 0) return fail("Lecture du manifeste interrompue.", true);
    if (!n) break;
    count += n;
  }
  if (!count || (file.length && count != file.length) || !file.complete())
    return fail("Le manifeste GitHub est arrivé incomplet.", true);
  StaticJsonDocument<768> doc;
  if (count == sizeof(raw) || deserializeJson(doc, raw, count) ||
      doc["schema"] != 1 || doc["target"] != ESPMAT_TARGET || doc["asset"] != "firmware.bin")
    return fail("Manifeste incompatible avec cette matrice.");
  out.version = doc["version"] | "";
  if(preparing && (doc["updater_asset"]!="updater.bin" || doc["updater_id"]!=MaintenancePlan::recoveryID))
    return fail("Le manifeste ne contient pas la maintenance de cette matrice.");
  out.sha = doc[preparing?"updater_sha256":"sha256"] | "";
  out.size = doc[preparing?"updater_size":"size"] | 0U;
  if (!parseUpdateVersion(out.version.c_str(), number) || (requested.length() && requested != out.version) ||
      out.size < 288 || out.size > destination->size || out.sha.length() != 64)
    return fail("Version, taille ou empreinte invalide.");
  for (unsigned i = 0; i < 64; ++i)
    if (!((out.sha[i] >= '0' && out.sha[i] <= '9') || (out.sha[i] >= 'a' && out.sha[i] <= 'f')))
      return fail("Empreinte SHA-256 invalide.");
  return true;
}

void pauseBeforeRetry(unsigned attempt) {
  const uint32_t start = millis();
  while (millis() - start < 400U * attempt) { http->handleClient(); delay(10); }
}

bool getRelease(Release& release) {
  for (unsigned attempt = 1; ; ++attempt) {
    if (readManifest(release)) return true;
    if (!retryable || attempt >= 4) return false;
    report(Standby::Stage::check, failure + " Nouvelle lecture du manifeste…");
    pauseBeforeRetry(attempt);
  }
}

class FirmwareStream {
  Download file;
  const String url;
  const size_t size;
  size_t received = 0;
  unsigned reconnects = 0;
  bool connected = false;
public:
  FirmwareStream(const String& asset, size_t bytes) : url(asset), size(bytes) {}
  int read(uint8_t* data, size_t capacity) {
    const size_t remaining = size - received;
    if (!remaining) return 0;
    const size_t amount = remaining < capacity ? remaining : capacity;
    for (unsigned attempt = 0; attempt < 4; ++attempt) {
      if (connected || file.open(url, received, size)) {
        connected = true;
        const int n = file.read(data, amount);
        if (n > 0) { received += n; return n; }
        fail("Téléchargement Wi-Fi interrompu.", true);
      }
      file.close();
      connected = false;
      if (!retryable || attempt == 3 || ++reconnects > 32) return -1;
      report(preparing ? Standby::Stage::prepare : Standby::Stage::download,
             failure + " Reprise à " + String(received) + " octets.");
      pauseBeforeRetry(attempt + 1);
    }
    return -1;
  }
  bool complete() {
    if (received != size) return false;
    if (file.length > 0) return true; // The validated Content-Length ends here.
    uint8_t extra;
    return file.read(&extra, 1) == 0 && file.complete();
  }
};

bool install(const Release& release) {
  FirmwareStream file(String(releases) + "download/v" + release.version + (preparing?"/updater.bin":"/firmware.bin"), release.size);
  // Reserve the transfer buffer only during maintenance. Normal radio and Bluetooth
  // operation on the 4 MiB board share the same internal RAM.
  constexpr size_t chunkSize = 4096;
  std::unique_ptr<uint8_t[]> buffer(new(std::nothrow) uint8_t[chunkSize]);
  if (!buffer) return fail("Mémoire insuffisante pour le téléchargement.");
  // Validate the ESP32 header before the first write to the inactive partition.
  constexpr int headerSize = 32;
  int got = 0;
  while (got < headerSize) {
    const int n = file.read(buffer.get() + got, headerSize - got);
    if (n <= 0) return false;
    got += n;
  }
  if (buffer[0] != 0xe9 || buffer[12] != 0 || buffer[13] != 0) return fail("Image incompatible avec l’ESP32.");
  if (!preparing && (!prefs.putString("target",release.version) || !prefs.putBool("dirty",true))) return fail("Écriture des réglages impossible.");
  esp_ota_handle_t handle;
  if (esp_ota_begin(destination, OTA_WITH_SEQUENTIAL_WRITES, &handle) != ESP_OK) return fail("Ouverture de la partition inactive impossible.");
  mbedtls_sha256_context hash;
  mbedtls_sha256_init(&hash);
  mbedtls_sha256_starts_ret(&hash, 0);
  const String marker = preparing ? String(MaintenancePlan::recoveryID) : String(ESPMAT_TARGET) + "/v" + release.version;
  unsigned matched = 0;
  bool productMatches = false;
  size_t total = 0;
  int n = got;
  while (n > 0 && total + n <= release.size) {
    for (int i = 0; !productMatches && i < n; ++i) {
      if (buffer[i] == uint8_t(marker.c_str()[matched])) {
        productMatches = ++matched == marker.length() + 1; // include the trailing NUL
      } else { matched = buffer[i] == uint8_t(marker[0]) ? 1 : 0; }
    }
    if (esp_ota_write(handle, buffer.get(), n) != ESP_OK) {
      fail("Échec d’écriture dans la mémoire de la matrice.");
      break;
    }
    mbedtls_sha256_update_ret(&hash, buffer.get(), n);
    total += n;
    const unsigned percent = 100 * total / release.size;
    if (percent / 10 > progress / 10) Serial.printf("[OTA] %u %% (%u/%u octets).\n", percent, total, release.size);
    progress = percent;
    screen.show(stage,progress);
    http->handleClient();
    delay(1);
    n = file.read(buffer.get(), chunkSize);
  }
  uint8_t digest[32];
  char hex[65];
  mbedtls_sha256_finish_ret(&hash, digest);
  mbedtls_sha256_free(&hash);
  for (unsigned i = 0; i < 32; ++i) snprintf(hex + i * 2, 3, "%02x", digest[i]);
  if (n != 0 || total != release.size) {
    Serial.printf("[OTA] Transfert arrêté à %u/%u octets.\n",total,release.size);
    esp_ota_abort(handle);
    return false;
  }
  report(Standby::Stage::verify,"Vérification du fichier reçu…");
  if (!file.complete() || !productMatches || release.sha != hex) {
    esp_ota_abort(handle);
    return fail("Le fichier reçu ne correspond pas au firmware annoncé. Installation annulée.");
  }
  if (esp_ota_end(handle)!=ESP_OK) return fail("Image ESP32 invalide.");
  // While preparing recovery, keep the running radio selected even after a power loss.
  if (!preparing && esp_ota_set_boot_partition(destination)!=ESP_OK) return fail("Validation du démarrage de la radio impossible.");
  return true;
}

void maintenancePage() {
  String page=F("<!doctype html><html lang=fr><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'><meta http-equiv=refresh content=4><title>Mise à jour · Acacias</title><style>*{box-sizing:border-box}body{background:#24281f;color:#edeccf;margin:8vh auto;max-width:37rem;padding:0 1rem;font:16px/1.5 system-ui}img{display:block;width:100%;image-rendering:pixelated;border:4px solid #444837;border-radius:.5rem}h1{font:2rem Georgia,serif}progress{width:100%;accent-color:#c9cc9f}button{font:inherit;padding:.5rem}</style><main><img src='/firmware/mire.png' width=640 alt='Mire de télévision Please Stand By'><h1>Mise à jour de la matrice</h1><p>");
  page+=message;page+="</p>";
  if(stage==Standby::Stage::prepare || stage==Standby::Stage::download)
    page+="<progress max=100 value="+String(progress)+"></progress> "+String(progress)+" %";
  page+=F("<p>Laisse la matrice alimentée jusqu’au redémarrage.</p>");
  if(!preparing && nextAttempt && prefs.getBool("dirty",false))
    page+=F("<button onclick=\"fetch('/api/firmware/retry',{method:'POST',headers:{'X-Matrix-Control':'1'}}).then(()=>location.reload())\">Réessayer avec la dernière version stable</button>");
  page+="</main></html>";
  http->sendHeader("Cache-Control","no-store");http->send(200,"text/html; charset=utf-8",page);
}
void status() {
  StaticJsonDocument<384> doc;
  doc["mode"]="updater"; doc["message"]=message; doc["percent"]=progress;
  doc["meter"]=stage==Standby::Stage::prepare || stage==Standby::Stage::download;
  String body; serializeJson(doc, body);
  http->sendHeader("Cache-Control", "no-store");
  http->send(200, "application/json", body);
}

const esp_partition_t* recoveryPartition(){
  return esp_partition_find_first(ESP_PARTITION_TYPE_APP,ESP_PARTITION_SUBTYPE_APP_OTA_1,"updater");
}
bool rememberRecovery(const esp_partition_t* partition){
  uint8_t digest[32];
  return partition && esp_partition_get_sha256(partition,digest)==ESP_OK &&
         prefs.putBytes("mireHash",digest,sizeof(digest))==sizeof(digest) &&
         prefs.putString("mireID",MaintenancePlan::recoveryID)>0;
}
void clearCompletedRadio(){
  if (prefs.getString("target","") == ESPMAT_VERSION) {
    prefs.remove("dirty");
    prefs.remove("target");
  }
}
void closePreparation(bool ok){
  const bool chainRadio = ok && MaintenancePlan::newer(nextRadio.c_str(), ESPMAT_VERSION);
  if (chainRadio) {
    if (!prefs.putString("target", nextRadio) || esp_ota_set_boot_partition(destination) != ESP_OK) {
      prefs.remove("target");
      failure = "Démarrage de la maintenance impossible.";
      ok = false;
    }
  }
  if (ok) prefs.remove("mireError");
  else prefs.putString("mireError", failure);
  if (!chainRadio) clearCompletedRadio();
  prefs.remove("mireNext");
  report(ok?Standby::Stage::done:Standby::Stage::retry,ok?"Mire prête. Redémarrage…":failure);
  delay(1200);ESP.restart();
}
void recover() {
  if(preparing){closePreparation(false);return;}
  report(Standby::Stage::retry,failure);
  if(!prefs.getBool("dirty",false) && destination && esp_ota_set_boot_partition(destination)==ESP_OK){
    prefs.putString("error",failure);prefs.remove("target");delay(800);ESP.restart();
  }
  nextAttempt=millis()+60000;
}
void startDisplay(bool flipped){
  const auto config=PanelHardware::config();
  auto* panel=new(std::nothrow) MatrixPanel_I2S_DMA(config);
  if(!panel || !panel->begin()){Serial.println("Maintenance sans affichage HUB75.");return;}
  PanelHardware::clock(*panel,PanelHardware::clockPhase,PanelHardware::clockDivider);
  const auto& pins=config.gpio;
  const int8_t driven[]={pins.r1,pins.g1,pins.b1,pins.r2,pins.g2,pins.b2,pins.a,pins.b,pins.c,pins.d,pins.lat,pins.oe,pins.clk};
  for(auto pin:driven)gpio_set_drive_capability(static_cast<gpio_num_t>(pin),GPIO_DRIVE_CAP_3);
  panel->setRotation(flipped?2:0);panel->setBrightness8(30);
  screen.attach(*panel);screen.show(Standby::Stage::wifi);
}
}

bool themeInstalled(Preferences& settings){
  uint8_t saved[32],actual[32];
  const auto* part=recoveryPartition();
  return part && settings.getString("mireID","")==MaintenancePlan::recoveryID &&
      settings.getBytes("mireHash",saved,sizeof(saved))==sizeof(saved)
      && esp_partition_get_sha256(part,actual)==ESP_OK && !memcmp(saved,actual,sizeof(saved));
}
bool begin(WebServer& web) {
  http=&web;
  prefs.begin("espmat-ota",false);
  requested=prefs.getString("target","");
  nextRadio=prefs.getString("mireNext","");
  const auto* running=esp_ota_get_running_partition();
  const auto* boot=esp_ota_get_boot_partition();
  destination=preparing?recoveryPartition():esp_partition_find_first(ESP_PARTITION_TYPE_APP,ESP_PARTITION_SUBTYPE_APP_OTA_0,"radio");
  bool ready = false;
  if(preparing){
    const bool completed=MaintenancePlan::completedRadio(requested.c_str(),prefs.getBool("dirty",false),ESPMAT_VERSION);
    const bool manual=nextRadio.length()!=0;
    ready=(manual || completed) && themeInstalled(prefs);
    if(!MaintenancePlan::prepareOnBoot(completed,manual,prefs.isKey("mireError"),ready)){prefs.end();return false;}
    requested=ESPMAT_VERSION; // Always fetch recovery from the release of the running radio.
  }else Serial.println(MaintenancePlan::recoveryID);
  if(!running || !boot || !destination ||
     !MaintenancePlan::validSlots(preparing,running->address,boot->address,destination->address,destination->size)){
    failure="Partitions de mise à jour incompatibles.";
    if(preparing){closePreparation(false);return true;}
    destination=nullptr; // Serve recovery status but never write an unexpected partition.
  }
  if(preparing && nextRadio.length() && nextRadio!=ESPMAT_VERSION &&
     !MaintenancePlan::newer(nextRadio.c_str(),ESPMAT_VERSION)){
    failure="Version de reprise invalide.";closePreparation(false);return true;
  }
  if (preparing && ready) {closePreparation(true);return true;}
  if (!preparing && destination) {
    // A power loss may occur just after the radio selected this boot partition.
    if (prefs.isKey("mireNext")) prefs.remove("mireNext");
    if (!themeInstalled(prefs)) rememberRecovery(running);
  }
#ifndef ESPMAT_RECOVERY_APP
  // Only the dedicated maintenance boot of the radio reaches here. Restore
  // Classic and BLE RAM to the heap for TLS and the panel until the next boot.
  esp_bt_controller_mem_release(ESP_BT_MODE_BTDM);
#endif
  Preferences wifi;
  wifi.begin("matrix-ui",true);
  const String ssid=wifi.getString("ssid",""),password=wifi.getString("password","");
  const bool flipped=wifi.getBool("flip180",true);
  wifi.end();startDisplay(flipped);
  snprintf(hostname,sizeof(hostname),"matrix-%06lx",(unsigned long)(ESP.getEfuseMac() & 0xffffff));
  useFirmwareDownloadBuffers();
  WiFi.persistent(false);
  WiFi.setHostname(hostname);
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(true);
  WiFi.begin(ssid.c_str(), password.c_str());
  configTime(0, 0, "pool.ntp.org", "time.cloudflare.com");
  http->on("/", HTTP_GET, maintenancePage);
  http->on("/firmware", HTTP_GET, maintenancePage);
  http->on("/firmware/mire.png",HTTP_GET,[](){serveCard(*http);});
  http->on("/api/firmware", HTTP_GET, status);
  http->on("/api/firmware/retry", HTTP_POST, []() {
    if (preparing || http->header("X-Matrix-Control") != "1" || !nextAttempt || !prefs.getBool("dirty", false)) {
      http->send(409, "text/plain", "Reprise indisponible."); return;
    }
    prefs.remove("target");
    requested = "";
    nextAttempt = 0;
    http->send(200, "text/plain", "Nouvelle tentative.");
  });
  const char* headers[] = {"X-Matrix-Control"};
  http->collectHeaders(headers, 1);
  started = millis();
  report(Standby::Stage::wifi,"Connexion au Wi-Fi pour la mise à jour…");return true;
}

void tick() {
  if (WiFi.isConnected() && !connectedServices) {
    Serial.printf("[OTA] Wi-Fi connecté (signal %d dBm, mémoire %u).\n", WiFi.RSSI(), ESP.getFreeHeap());
    http->begin();
    if (MDNS.begin(hostname)) MDNS.addService("http", "tcp", 80);
    connectedServices = true;
  }
  if (connectedServices) http->handleClient();
  if (nextAttempt && int32_t(millis() - nextAttempt) < 0) { delay(10); return; }
  nextAttempt = 0;
  if (!WiFi.isConnected() || time(nullptr) < 1704067200) {
    if (millis() - started > 60000) {
      fail("Wi-Fi ou synchronisation de l’heure indisponible.");
      recover();
    }
    delay(20); return;
  }
  if(!destination){fail("Partition de maintenance incompatible.");recover();return;}
  Release release;
  progress = 0;
  report(Standby::Stage::check,"Vérification de la version GitHub…");
  if (!getRelease(release)) { recover(); return; }
  report(preparing?Standby::Stage::prepare:Standby::Stage::download,preparing?"Installation de la mire dans le programme de maintenance…":"Installation de la radio v"+release.version+"…");
  if (!install(release)) { recover(); return; }
  if(preparing){
    if(!rememberRecovery(destination)){fail("Mémorisation de la maintenance impossible.");recover();return;}
    closePreparation(true);return;
  }
  report(Standby::Stage::done,"Firmware vérifié. Redémarrage de la radio.");
  delay(500); ESP.restart();
}
}
