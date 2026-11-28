#include <Arduino.h>
#include <ArduinoJson.h>
#include <base64.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <WebServer.h>
#include <WiFi.h>
#include "BoxDial.h"
#include "FirmwareUpdate.h"
#include "FirmwareVersion.h"
#include "LiveState.h"
#include "RemoteMessages.h"
#include "SpotifyDisplay.h"
#include "UpdateMaintenance.h"

extern const char page[] asm("_binary_web_box_html_start");
extern const char radioManifest[] asm("_binary_web_radio_webmanifest_start");
extern const char clipTemplate[] asm("_binary_web_radio_mobileconfig_in_start");
extern const uint8_t icon192[] asm("_binary_docs_icon_192_png_start"),icon192End[] asm("_binary_docs_icon_192_png_end");
extern const uint8_t icon512[] asm("_binary_docs_icon_512_png_start"),icon512End[] asm("_binary_docs_icon_512_png_end");
extern const uint8_t art[] asm("_binary_media_box_themes_png_start"),artEnd[] asm("_binary_media_box_themes_png_end");
namespace {
class BoxServer : public WebServer {
public:
  using WebServer::WebServer;
  bool listening(){return bool(_server);}
};
BoxServer server(80);Preferences settings;DNSServer dns;
MatrixPanel_I2S_DMA* panel; String host,ssid,password,apName,apPass;
bool maintenance,ap=false,online=false,mdns=false,flipped=true;
bool displayOn=true;
uint32_t disconnectedAt=0,applyAt=0,apShown=0,lastPaint=0,connectedAt=0;bool joining=false;
uint8_t brightness=30,appliedBrightness=0;
void applyBrightness(bool showServiceScreen){
  const uint8_t target=(displayOn || showServiceScreen) ? brightness : 0;
  if(target==appliedBrightness)return;
  panel->setBrightness8(target);appliedBrightness=target;
}
void sendJson(int status,const JsonDocument& doc){
  String body;serializeJson(doc,body);server.sendHeader("Cache-Control","no-store");server.send(status,"application/json; charset=utf-8",body);
}
void error(int code,const char* message){StaticJsonDocument<224> d;d["error"]=message;sendJson(code,d);}
void ok(){server.send(200,"application/json","{\"ok\":true}");}
bool control(){
  if(server.header("X-Matrix-Control")=="1")return true;
  error(403,"Ouvre les réglages de la boîte.");return false;
}
void home(){
  server.sendHeader("Referrer-Policy","no-referrer");server.sendHeader("X-Frame-Options","DENY");server.sendHeader("Cache-Control","no-store");
  server.send_P(200,"text/html; charset=utf-8",page);
}
void iphoneProfile(){
  char node[13];
  snprintf(node,sizeof(node),"%012llx",(unsigned long long)(ESP.getEfuseMac() & 0xffffffffffffULL));
  const size_t iconSize=icon192End-icon192;
  const String icon=base64::encode(icon192,iconSize);
  String profile;
  if(icon.length()<4*((iconSize+2)/3) || !profile.reserve(strlen(clipTemplate)+icon.length()+128)){
    error(503,"Mémoire insuffisante pour créer le profil. Réessaie dans un instant.");
    return;
  }
  profile+=clipTemplate;
  profile.replace("@NODE@",node);
  profile.replace("@HOST@",host);
  profile.replace("@ICON@",icon);
  server.sendHeader("Cache-Control","no-store");
  server.sendHeader("Content-Disposition","attachment; filename=\"Radio-Acacias.mobileconfig\"");
  server.send(200,"application/x-apple-aspen-config",profile);
}
void startAP(){
  if(!ap){WiFi.mode(WIFI_AP_STA);ap=WiFi.softAP(apName.c_str(),apPass.c_str());if(ap)dns.start(53,"*",WiFi.softAPIP());}
  apShown=millis();
}
void network(){
  const auto now=millis();
  if(joining && int32_t(now-applyAt)>=0){
    joining=false;startAP();WiFi.disconnect(false,false);WiFi.begin(ssid.c_str(),password.c_str());disconnectedAt=now;
  }
  const bool connected=WiFi.isConnected();
  if(connected!=online){
    online=connected;
    if(mdns){MDNS.end();mdns=false;}
    if(connected){
      connectedAt=now;mdns=MDNS.begin(host.c_str());if(mdns)MDNS.addService("http","tcp",80);
      configTzTime(LiveState::parisTimezone,"pool.ntp.org","time.cloudflare.com");
    }else disconnectedAt=now;
  }
  if(!connected && !ap && now-disconnectedAt>20000)startAP();
  if(connected && ap && now-connectedAt>90000 && now-apShown>90000){dns.stop();WiFi.softAPdisconnect(true);ap=false;}
  static uint32_t listenAt=0;
  if(!connected && !ap && server.listening())server.stop();
  if((connected || ap) && !server.listening() && int32_t(now-listenAt)>=0){server.begin();listenAt=now+2000;}
  if(ap)dns.processNextRequest();
}
void routes(){
  for(const char* path:{"/","/radio","/panel","/setup"})server.on(path,HTTP_GET,home);
  server.on("/radio.webmanifest",HTTP_GET,[](){server.send_P(200,"application/manifest+json",radioManifest);});
  server.on("/apple-touch-icon.png",HTTP_GET,[](){server.send_P(200,"image/png",(const char*)icon192,icon192End-icon192);});
  server.on("/radio-512.png",HTTP_GET,[](){server.send_P(200,"image/png",(const char*)icon512,icon512End-icon512);});
  server.on("/radio.mobileconfig",HTTP_GET,iphoneProfile);
  server.on("/themes.png",HTTP_GET,[](){server.send_P(200,"image/png",(const char*)art,artEnd-art);});
  server.on("/api/radio",HTTP_GET,[](){
    StaticJsonDocument<1536> d;d["edition"]="Acacias/box/1";d["version"]=ESPMAT_VERSION;d["layout"]=BoxThemes::ids[BoxDial::theme()];
    d["ssid"]=WiFi.isConnected()?WiFi.SSID():"";d["online"]=WiFi.isConnected();d["flip"]=flipped;d["brightness"]=brightness;d["displayOn"]=displayOn;
    SpotifyDisplay::status(d.createNestedObject("spotify"),millis());sendJson(200,d);
  });
  server.on("/api/theme",HTTP_POST,[](){
    if(!control())return;
    if(!BoxDial::choose(server.arg("id"))){error(400,"Impossible de sélectionner ce cadran.");return;}ok();
  });
  server.on("/api/display",HTTP_POST,[](){
    if(!control())return;
    String value=server.arg("brightness"),flip=server.arg("flip");
    int n=value.toInt();
    if(String(n)!=value || n<1 || n>255 || (flip!="0" && flip!="1")){error(400,"Réglage invalide.");return;}
    if(!settings.putBool("flip180",flip=="1")||!settings.putUChar("boxBright",n)){error(507,"Réglage non enregistré.");return;}
    flipped=flip=="1";brightness=n;panel->setRotation(flipped?2:0);ok();
  });
  server.on("/api/display/power",HTTP_POST,[](){
    if(!control())return;
    const String value=server.arg("on");
    if(value!="0" && value!="1"){error(400,"État de l’écran invalide.");return;}
    const bool on=value=="1";
    if(on!=displayOn && !settings.putBool("displayOn",on)){error(507,"État de l’écran non enregistré.");return;}
    displayOn=on;ok();
  });
  server.on("/api/wifi",HTTP_POST,[](){
    if(!control())return;String name=server.arg("ssid"),pass=server.arg("password");
    if(!name.length() || name.length()>32 || pass.length()>63 || (pass.length() && pass.length()<8)){error(400,"Vérifie le réseau et le mot de passe.");return;}
    if(settings.putString("password",pass)!=pass.length() || !settings.putString("ssid",name)){
      settings.putString("password",password);error(507,"Réseau non enregistré.");return;
    }
    ssid=name;password=pass;joining=true;applyAt=millis()+600;ok();
  });
  server.on("/api/radio/spotify",HTTP_POST,[](){
    if(!control())return;String action=server.arg("action");StaticJsonDocument<768> d;
    if(action=="forget"){if(!SpotifyDisplay::forget()){error(500,"Dissociation impossible.");return;}}
    else if(!WiFi.isConnected()){error(409,"Connecte la boîte au Wi-Fi.");return;}
    else if(action=="authorize"){
      String url=SpotifyDisplay::authorize(server.arg("client"));if(!url.length()){error(400,"Client ID Spotify invalide.");return;}d["url"]=url;
    }else if(action=="complete"){
      if(!SpotifyDisplay::complete(server.arg("state"),server.arg("code"))){error(400,"Retour Spotify expiré ou invalide.");return;}
    }else{error(400,"Action inconnue.");return;}
    d["ok"]=true;sendJson(200,d);
  });
  server.onNotFound([](){
    if(ap && server.method()==HTTP_GET){server.sendHeader("Location","http://"+WiFi.softAPIP().toString()+"/setup");server.send(302,"text/plain","");}
    else error(404,"Page inconnue.");
  });
}
void line(const String& text,int y,uint16_t color){
  panel->setTextColor(color);panel->setCursor(std::max(0,(64-int(text.length())*6)/2),y);panel->print(text);
}
void physicalButton(){
  static bool pressed=false,handled=false;static uint32_t since=0;
  const bool low=!digitalRead(0);
  if(low && !pressed){since=millis();handled=false;}
  if(low && !handled && millis()-since>=2500){startAP();handled=true;}
  if(!low && pressed && !handled && millis()-since>=40)BoxDial::choose(BoxThemes::ids[(BoxDial::theme()+1)%BoxThemes::count]);
  pressed=low;
}
}
void setup(){
  Serial.begin(115200);maintenance=UpdateMaintenance::begin(server);if(maintenance)return;
  auto cfg=PanelHardware::config();panel=new MatrixPanel_I2S_DMA(cfg);if(!panel->begin()){delete panel;panel=nullptr;return;}
  PanelHardware::clock(*panel,PanelHardware::clockPhase,PanelHardware::clockDivider);
  const auto& g=cfg.gpio;for(const int8_t p:{g.r1,g.g1,g.b1,g.r2,g.g2,g.b2,g.a,g.b,g.c,g.d,g.lat,g.oe,g.clk})
    gpio_set_drive_capability(static_cast<gpio_num_t>(p),GPIO_DRIVE_CAP_3);
  if(!settings.begin("matrix-ui",false)){delete panel;panel=nullptr;return;}
  flipped=settings.getBool("flip180",true);brightness=settings.getUChar("boxBright",30);
  displayOn=settings.getBool("displayOn",true);
  panel->setRotation(flipped?2:0);appliedBrightness=displayOn?brightness:0;panel->setBrightness8(appliedBrightness);panel->setTextWrap(false);pinMode(0,INPUT_PULLUP);
  char suffix[7];snprintf(suffix,sizeof(suffix),"%06lx",(unsigned long)(ESP.getEfuseMac()&0xffffff));
  host=String("matrix-")+suffix;apName=String("Matrix-")+suffix;apPass=settings.getString("apPassword","");
  if(apPass.length()<8){char pass[11];snprintf(pass,sizeof(pass),"%08lx",(unsigned long)esp_random());apPass=pass;settings.putString("apPassword",pass);}
  ssid=settings.getString("ssid","");password=settings.getString("password","");
  BoxDial::begin(settings,*panel);setenv("TZ",LiveState::parisTimezone,1);tzset();
  WiFi.persistent(false);WiFi.setHostname(host.c_str());WiFi.mode(WIFI_STA);WiFi.setSleep(false);WiFi.setAutoReconnect(true);
  if(ssid.length())WiFi.begin(ssid.c_str(),password.c_str());else startAP();
  const char* headers[]={"X-Matrix-Control","Origin"};server.collectHeaders(headers,2);
  registerFirmwareUpdate(server,*panel);RemoteMessages::begin(server,settings);routes();
}
void loop(){
  if(maintenance){UpdateMaintenance::tick();return;}
  if(!panel){delay(100);return;}
  network();server.handleClient();physicalButton();BoxDial::network();
  if(drawFirmwareScreen()){applyBrightness(true);delay(1);return;}
  const char* pin=RemoteMessages::pairingCode();
  const bool showSetup=pin || (ap && (!ssid.length() || millis()-apShown<25000));
  applyBrightness(showSetup);
  if(showSetup){
    if(millis()-lastPaint>=180){
      lastPaint=millis();panel->clearScreen();const auto ink=panel->color565(255,232,190);
      if(pin){line("APPAREIL",0,ink);line(RemoteMessages::fingerprint(),11,ink);line(pin,23,ink);}
      else{
        if((millis()/4000)%2){line("WI-FI",0,ink);line(apName.substring(0,7),10,ink);line(apName.substring(7),21,ink);}
        else{line("CLE WI-FI",0,ink);line(apPass.substring(0,8),10,ink);line(apPass.substring(8),21,ink);}
      }
      panel->flipDMABuffer();
    }
  }else BoxDial::draw();
  delay(1);
}
