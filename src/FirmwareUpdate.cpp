#include "FirmwareUpdate.h"
#include "FirmwareVersion.h"
#include "MaintenancePlan.h"
#include "UpdateMaintenance.h"
#include "StandbyPanel.h"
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
uint8_t attempts=0;
bool retryTheme=false, previewing=false;
uint32_t previewAt=0;
Standby::Stage previewStage=Standby::Stage::card;
StandbyPanel screen;
bool hasCode(){return attempts && millis()-issued<120000;}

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
  const bool theme=http->arg("kind")=="mire";
  if(theme ? (version!=ESPMAT_VERSION || !update.isKey("mireError")) : !MaintenancePlan::newer(version.c_str(),ESPMAT_VERSION)){
    reply(400, "Choisis une version stable plus récente.");
    return;
  }
  if (issued && millis() - issued < 15000) { reply(429, "Patiente quelques secondes avant de redemander un code."); return; }
  retryTheme=theme;requestedVersion=version;
  previewing=false;
  issued = millis();
  attempts = 5;
  snprintf(code, sizeof(code), "%06lu", (unsigned long)(esp_random() % 1000000));
  reply(200, "Saisis les six chiffres affichés sur la matrice.");
}

void install() {
  if (!controlAllowed()) return;
  if (!hasCode()) { reply(403, "Demande un nouveau code sur la matrice."); return; }
  if (http->arg("code") != code) {
    --attempts;
    reply(403, "Code incorrect. Vérifie les six chiffres sur la matrice.");
    return;
  }
  attempts = 0;
  const esp_partition_t* updater = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_1, "updater");
  const bool ready=UpdateMaintenance::themeInstalled(update);
  if(!ready || retryTheme){
    // The radio remains the selected boot image until its inactive recovery image validates.
    if(!update.putString("mireNext",requestedVersion)){reply(500,"Préparation de la mire impossible.");return;}
  }else if(!updater || !update.putString("target",requestedVersion) || esp_ota_set_boot_partition(updater)!=ESP_OK){
    update.remove("target");
    reply(500, "Impossible de lancer la maintenance. La radio continue de fonctionner.");
    return;
  }
  update.remove("error");
  screen.show(Standby::Stage::card);
  reply(200, "Mise à jour lancée. La matrice va redémarrer.");
  delay(300);
  ESP.restart();
}
}

bool drawFirmwareScreen(){
  if(hasCode()){screen.show(Standby::Stage::code,0,code);return true;}
  if(previewing && millis()-previewAt<5000){screen.show(previewStage);return true;}
  previewing=false;screen.dismiss();return false;
}

void registerFirmwareUpdate(WebServer& server,MatrixPanel_I2S_DMA& panel){
  screen.attach(panel, true);
  http = &server;
  update.begin("espmat-ota", false);
  if (update.getString("target", "") == ESPMAT_VERSION) {
    previewing=true;previewAt=millis();previewStage=Standby::Stage::done;
    update.remove("dirty");
    update.remove("target");
    update.remove("error");
  }
  server.on("/firmware", HTTP_GET, []() {
    http->sendHeader("Cache-Control", "no-store");
    http->sendHeader("X-Frame-Options", "DENY");
    http->send_P(200, "text/html; charset=utf-8", updatePage);
  });
  server.on("/firmware/mire.png",HTTP_GET,[](){UpdateMaintenance::serveCard(*http);});
  server.on("/api/firmware/preview",HTTP_POST,[](){
    if(!controlAllowed())return;
    if(hasCode()){reply(409,"Le code de mise à jour est affiché sur la matrice.");return;}
    previewStage=Standby::Stage::card;previewAt=millis();previewing=true;
    reply(200,"La mire s’affiche pendant cinq secondes.");
  });
  server.on("/api/firmware", HTTP_GET, []() {
    StaticJsonDocument<640> info;
    info["mode"] = "radio";
    info["version"] = ESPMAT_VERSION;
    info["build"] = ESPMAT_MARKER;
    info["error"] = update.getString("error", "");
    info["themeError"]=update.getString("mireError","");
    String body;
    serializeJson(info, body);
    http->sendHeader("Cache-Control", "no-store");
    http->send(200, "application/json", body);
  });
  server.on("/api/firmware/code", HTTP_POST, challenge);
  server.on("/api/firmware/install", HTTP_POST, install);
}
