#include "FirmwareUpdate.h"
#include "FirmwareVersion.h"
#include "UpdateVersion.h"
#include <ArduinoJson.h>
#include <Preferences.h>
#include <WiFi.h>
#include <esp_ota_ops.h>

extern const char updatePage[] asm("_binary_web_firmware_html_start");

namespace {
WebServer* http;
Preferences update;
char code[7] = {};
String requestedVersion;
uint32_t issued = 0;
uint8_t attempts = 0;

void reply(int status, const char* message) {
  http->sendHeader("Cache-Control", "no-store");
  http->send(status, "text/plain; charset=utf-8", message);
}

bool controlAllowed() {
  if (http->header("X-Matrix-Control") != "1") {
    reply(403, "Ouvre la page de mise à jour de la matrice.");
    return false;
  }
  if (!WiFi.isConnected()) {
    reply(409, "Connecte d’abord la matrice à ton réseau Wi-Fi.");
    return false;
  }
  return true;
}

void challenge() {
  if (!controlAllowed()) return;
  const String version = http->arg("version");
  uint32_t here, next;
  if (!parseUpdateVersion(version.c_str(), next) || !parseUpdateVersion(ESPMAT_VERSION, here) || next <= here) {
    reply(400, "Choisis une version stable plus récente.");
    return;
  }
  if (issued && millis() - issued < 15000) { reply(429, "Patiente quelques secondes avant de redemander un code."); return; }
  requestedVersion = version;
  issued = millis();
  attempts = 5;
  snprintf(code, sizeof(code), "%06lu", (unsigned long)(esp_random() % 1000000));
  reply(200, "Saisis les six chiffres affichés sur la matrice.");
}

void install() {
  if (!controlAllowed()) return;
  if (!firmwarePairingCode()) { reply(403, "Demande un nouveau code sur la matrice."); return; }
  if (http->arg("code") != code) {
    --attempts;
    reply(403, "Code incorrect. Vérifie les six chiffres sur la matrice.");
    return;
  }
  attempts = 0;
  const esp_partition_t* updater = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_1, "updater");
  if (!updater || !update.putString("target", requestedVersion) || esp_ota_set_boot_partition(updater) != ESP_OK) {
    update.remove("target");
    reply(500, "Impossible de lancer la maintenance. La radio continue de fonctionner.");
    return;
  }
  update.remove("error");
  reply(200, "Mise à jour lancée. La matrice va redémarrer.");
  delay(300);
  ESP.restart();
}
}

const char* firmwarePairingCode() {
  return attempts && millis() - issued < 120000 ? code : nullptr;
}

void registerFirmwareUpdate(WebServer& server) {
  http = &server;
  update.begin("espmat-ota", false);
  if (update.getString("target", "") == ESPMAT_VERSION) {
    update.remove("target");
    update.remove("dirty");
    update.remove("error");
  }
  server.on("/firmware", HTTP_GET, []() {
    http->sendHeader("Cache-Control", "no-store");
    http->sendHeader("X-Frame-Options", "DENY");
    http->send_P(200, "text/html; charset=utf-8", updatePage);
  });
  server.on("/api/firmware", HTTP_GET, []() {
    StaticJsonDocument<384> info;
    info["mode"] = "radio";
    info["version"] = ESPMAT_VERSION;
    info["build"] = ESPMAT_MARKER;
    info["error"] = update.getString("error", "");
    String body;
    serializeJson(info, body);
    http->sendHeader("Cache-Control", "no-store");
    http->send(200, "application/json", body);
  });
  server.on("/api/firmware/code", HTTP_POST, challenge);
  server.on("/api/firmware/install", HTTP_POST, install);
}
