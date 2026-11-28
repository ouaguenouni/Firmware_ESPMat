// This program runs in ota_1 while it updates the larger radio in ota_0.
#include <Arduino.h>
#include <ArduinoJson.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>
#include <esp_http_client.h>
#include <esp_ota_ops.h>
#include <mbedtls/sha256.h>
#include "FirmwareVersion.h"
#include "UpdateVersion.h"

// WiFiClientSecure shadows the IDF header with Arduino's custom-bundle variant.
// Use the IDF entry point linked to the framework's built-in root CA bundle.
extern "C" esp_err_t esp_crt_bundle_attach(void* config);

namespace {
constexpr char releases[] = "https://github.com/ouaguenouni/Firmware_ESPMat/releases/";
constexpr char updaterID[] = "ESPMat/recovery/1";
WebServer server(80);
Preferences prefs;
const esp_partition_t* radio;
String requested, message, failure;
unsigned progress = 0;
bool connectedServices = false;
uint32_t started, nextAttempt;
char hostname[24];

void report(const String& text) {
  message = text;
  Serial.println("[Firmware] " + text);
}

bool fail(const char* text) { failure = text; return false; }

bool trustedURL(const String& url) {
  return url.startsWith("https://github.com/") ||
         url.startsWith("https://release-assets.githubusercontent.com/") ||
         url.startsWith("https://objects.githubusercontent.com/");
}

class Download {
  esp_http_client_handle_t client = nullptr;
  String location;
  static esp_err_t header(esp_http_client_event_t* event) {
    if (event->event_id == HTTP_EVENT_ON_HEADER && strcasecmp(event->header_key, "Location") == 0) {
      static_cast<Download*>(event->user_data)->location = event->header_value;
    }
    return ESP_OK;
  }
 public:
  int length = 0;
  ~Download() { close(); }
  void close() {
    if (client) { esp_http_client_cleanup(client); client = nullptr; }
  }
  bool open(String url) {
    for (unsigned hop = 0; hop <= 4; ++hop) {
      if (!trustedURL(url)) return fail("Adresse de téléchargement refusée.");
      close();
      location = "";
      esp_http_client_config_t cfg = {};
      cfg.url = url.c_str();
      cfg.timeout_ms = 15000;
      cfg.disable_auto_redirect = true;
      cfg.crt_bundle_attach = esp_crt_bundle_attach;
      cfg.user_agent = "Firmware-ESPMat/1";
      cfg.event_handler = header;
      cfg.user_data = this;
      cfg.buffer_size = 4096;
      cfg.buffer_size_tx = 3072; // Signed GitHub asset URLs can exceed 1 KiB.
      client = esp_http_client_init(&cfg);
      if (!client || esp_http_client_open(client, 0) != ESP_OK) return fail("Connexion sécurisée à GitHub impossible.");
      length = esp_http_client_fetch_headers(client);
      const int status = esp_http_client_get_status_code(client);
      if (status == 200 && length >= 0) return true;
      if (status != 301 && status != 302 && status != 303 && status != 307 && status != 308) {
        failure = "GitHub a répondu HTTP " + String(status) + ".";
        return false;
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

bool getRelease(Release& out) {
  uint32_t number;
  if (requested.length() && !parseUpdateVersion(requested.c_str(), number)) return fail("Version demandée invalide.");
  const String prefix = requested.isEmpty() ? "latest/download/" : "download/v" + requested + "/";
  Download file;
  if (!file.open(String(releases) + prefix + "manifest.json")) return false;
  char raw[768];
  int count = 0;
  while (count < int(sizeof(raw))) {
    const int n = file.read(raw + count, sizeof(raw) - count);
    if (n < 0) return fail("Lecture du manifeste interrompue.");
    if (!n) break;
    count += n;
  }
  StaticJsonDocument<768> doc;
  if (!count || count == sizeof(raw) || !file.complete() || deserializeJson(doc, raw, count) ||
      doc["schema"] != 1 || doc["target"] != ESPMAT_TARGET || doc["asset"] != "firmware.bin")
    return fail("Manifeste incompatible avec cette matrice.");
  out.version = doc["version"] | "";
  out.sha = doc["sha256"] | "";
  out.size = doc["size"] | 0U;
  if (!parseUpdateVersion(out.version.c_str(), number) || (requested.length() && requested != out.version) ||
      out.size < 288 || out.size > radio->size || out.sha.length() != 64)
    return fail("Version, taille ou empreinte invalide.");
  for (unsigned i = 0; i < 64; ++i)
    if (!((out.sha[i] >= '0' && out.sha[i] <= '9') || (out.sha[i] >= 'a' && out.sha[i] <= 'f')))
      return fail("Empreinte SHA-256 invalide.");
  return true;
}

bool install(const Release& release) {
  Download file;
  if (!file.open(String(releases) + "download/v" + release.version + "/firmware.bin")) return false;
  if (file.length && size_t(file.length) != release.size) return fail("Taille du fichier GitHub incorrecte.");
  static uint8_t buffer[4096];
  // Read and validate the ESP32 image header before erasing any part of the radio.
  constexpr int headerSize = 32;
  int got = 0;
  while (got < headerSize) {
    const int n = file.read(buffer + got, headerSize - got);
    if (n <= 0) return fail("En-tête du firmware incomplet.");
    got += n;
  }
  if (buffer[0] != 0xe9 || buffer[12] != 0 || buffer[13] != 0) return fail("Image incompatible avec l’ESP32.");
  if (!prefs.putString("target", release.version) || !prefs.putBool("dirty", true)) return fail("Écriture des réglages impossible.");
  esp_ota_handle_t handle;
  if (esp_ota_begin(radio, OTA_WITH_SEQUENTIAL_WRITES, &handle) != ESP_OK) return fail("Ouverture de la partition radio impossible.");
  mbedtls_sha256_context hash;
  mbedtls_sha256_init(&hash);
  mbedtls_sha256_starts_ret(&hash, 0);
  const String marker = String(ESPMAT_TARGET) + "/v" + release.version;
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
    if (esp_ota_write(handle, buffer, n) != ESP_OK) break;
    mbedtls_sha256_update_ret(&hash, buffer, n);
    total += n;
    progress = 100 * total / release.size;
    server.handleClient();
    delay(1);
    n = file.read(buffer, sizeof(buffer));
  }
  uint8_t digest[32];
  char hex[65];
  mbedtls_sha256_finish_ret(&hash, digest);
  mbedtls_sha256_free(&hash);
  for (unsigned i = 0; i < 32; ++i) snprintf(hex + i * 2, 3, "%02x", digest[i]);
  if (n != 0 || total != release.size || !file.complete() || !productMatches || release.sha != hex) {
    esp_ota_abort(handle);
    return fail("Téléchargement incomplet ou firmware non conforme. La maintenance réessaiera.");
  }
  if (esp_ota_end(handle) != ESP_OK || esp_ota_set_boot_partition(radio) != ESP_OK)
    return fail("Validation du démarrage de la radio impossible.");
  return true;
}

void maintenancePage() {
  String page = F("<!doctype html><html lang=fr><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'><meta http-equiv=refresh content=5><title>Mise à jour</title><main style='max-width:34rem;margin:10vh auto;padding:1rem;font:18px system-ui'><h1>Mise à jour de la matrice</h1><p>");
  page += message;
  page += "</p><progress max=100 value=" + String(progress) + "></progress><p>Laisse la matrice alimentée. Cette page se rafraîchit automatiquement.</p>";
  if (nextAttempt && prefs.getBool("dirty", false))
    page += F("<button onclick=\"fetch('/api/firmware/retry',{method:'POST',headers:{'X-Matrix-Control':'1'}}).then(()=>location.reload())\">Réessayer avec la dernière version stable</button>");
  page += "</main></html>";
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "text/html; charset=utf-8", page);
}
void status() {
  StaticJsonDocument<384> doc;
  doc["mode"] = "updater"; doc["message"] = message; doc["percent"] = progress;
  String body; serializeJson(doc, body);
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", body);
}

void recover() {
  report(failure);
  if (!prefs.getBool("dirty", false) && radio && esp_ota_set_boot_partition(radio) == ESP_OK) {
    prefs.putString("error", failure);
    prefs.remove("target");
    delay(800);
    ESP.restart();
  }
  nextAttempt = millis() + 60000;
}
}

void setup() {
  Serial.begin(115200);
  Serial.println(updaterID);
  prefs.begin("espmat-ota", false);
  requested = prefs.getString("target", "");
  radio = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0, "radio");
  Preferences wifi;
  wifi.begin("matrix-ui", true);
  const String ssid = wifi.getString("ssid", ""), password = wifi.getString("password", "");
  wifi.end();
  snprintf(hostname, sizeof(hostname), "matrix-%06lx", (unsigned long)(ESP.getEfuseMac() & 0xffffff));
  WiFi.persistent(false);
  WiFi.setHostname(hostname);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(ssid.c_str(), password.c_str());
  configTime(0, 0, "pool.ntp.org", "time.cloudflare.com");
  server.on("/", HTTP_GET, maintenancePage);
  server.on("/firmware", HTTP_GET, maintenancePage);
  server.on("/api/firmware", HTTP_GET, status);
  server.on("/api/firmware/retry", HTTP_POST, []() {
    if (server.header("X-Matrix-Control") != "1" || !nextAttempt || !prefs.getBool("dirty", false)) {
      server.send(409, "text/plain", "Reprise indisponible."); return;
    }
    prefs.remove("target");
    requested = "";
    nextAttempt = 0;
    server.send(200, "text/plain", "Nouvelle tentative.");
  });
  const char* headers[] = {"X-Matrix-Control"};
  server.collectHeaders(headers, 1);
  started = millis();
  report("Connexion au Wi-Fi pour la mise à jour…");
}

void loop() {
  if (WiFi.isConnected() && !connectedServices) {
    server.begin();
    if (MDNS.begin(hostname)) MDNS.addService("http", "tcp", 80);
    connectedServices = true;
  }
  if (connectedServices) server.handleClient();
  if (nextAttempt && int32_t(millis() - nextAttempt) < 0) { delay(10); return; }
  nextAttempt = 0;
  if (!WiFi.isConnected() || time(nullptr) < 1704067200) {
    if (millis() - started > 60000) {
      fail("Wi-Fi ou synchronisation de l’heure indisponible.");
      recover();
    }
    delay(20); return;
  }
  const auto* running = esp_ota_get_running_partition();
  if (!radio || !running || running->subtype != ESP_PARTITION_SUBTYPE_APP_OTA_1) {
    fail("Partition de maintenance incompatible."); recover(); return;
  }
  Release release;
  progress = 0;
  report("Vérification de la version GitHub…");
  if (!getRelease(release)) { recover(); return; }
  report("Installation de la version v" + release.version + "…");
  if (!install(release)) { recover(); return; }
  report("Firmware vérifié. Redémarrage de la radio.");
  delay(500); ESP.restart();
}
