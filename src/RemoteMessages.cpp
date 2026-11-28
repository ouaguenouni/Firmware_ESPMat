#include "RemoteMessages.h"
#include "RemoteEnvelope.h"
#include "RemoteNotice.h"
#include <WiFi.h>
#include <esp_http_client.h>
#include <esp_system.h>
#include <time.h>

extern "C" esp_err_t esp_crt_bundle_attach(void*);
namespace RemoteMessages {
namespace {
using namespace RemoteEnvelope;
constexpr char slot[]="msgPeer1";
constexpr unsigned pairMs=180000, pollMs=16000;
struct Peer { Keys keys; uint8_t point[pointSize]; uint64_t last; };
Peer active{},candidate{};
Preferences* prefs;
WebServer* http;
bool enabled=false;
uint8_t attempts=0, pendingSender[pointSize]={};
char pin[7]={}, check[7]={};
uint32_t pairingAt=0,generation=0,nextPoll=0;
bool triedPair=false,scheduled=false;
Notice notice;

// Only the network task touches the snapshot and result between prepare and finish.
struct Poll { Keys keys; uint64_t last; uint32_t generation,started,lookbackSeconds; } job;
struct Reply { Message newest; bool ok=false; unsigned retry=0; } result;
uint32_t previousPoll=0;
bool polled=false;

void hex(const uint8_t* bytes,size_t n,char* out){
  const char alphabet[]="0123456789abcdef";
  for(size_t i=0;i<n;i++){out[2*i]=alphabet[bytes[i]>>4];out[2*i+1]=alphabet[bytes[i]&15];}
  out[2*n]=0;
}
String publicText(const Peer& peer){
  uint8_t out[92]={};size_t n=0;
  if(mbedtls_base64_encode(out,sizeof(out),&n,peer.point,pointSize))return "";
  return String(reinterpret_cast<const char*>(out));
}
void send(int status,const String& body){
  http->sendHeader("Cache-Control","no-store");http->send(status,"application/json; charset=utf-8",body);
}
void fail(int status,const char* text){send(status,String("{\"error\":\"")+text+"\"}");}
void eraseCandidate(){attempts=0;mbedtls_platform_zeroize(&candidate,sizeof(candidate));}
int randomBytes(void*,unsigned char* bytes,size_t n){esp_fill_random(bytes,n);return 0;}
void resetDelivery(){++generation;scheduled=false;polled=false;notice.clear();}
void pairing(){
  if(http->header("X-Matrix-Control")!="1"){fail(403,"Ouvre les réglages de la radio.");return;}
  if(!WiFi.isConnected()){fail(409,"Connecte la matrice au Wi-Fi.");return;}
  String action=http->arg("action");
  if(action=="start" || action=="remove"){
    uint8_t sender[pointSize]={};
    if(action=="start" && !sshPoint(http->arg("public").c_str(),sender)){fail(400,"Clé publique SSH P-256 invalide.");return;}
    if(action=="remove" && !enabled){fail(409,"Aucun ordinateur associé.");return;}
    if(pairingCode()){
      if(memcmp(sender,pendingSender,pointSize)){fail(409,"Une autre association est en cours. Attends trois minutes.");return;}
    }else{
      if(triedPair && millis()-pairingAt<15000){fail(429,"Attends quelques secondes.");return;}
      triedPair=true;pairingAt=millis();eraseCandidate();
      if(action=="start" && !exchange(sender,candidate.point,candidate.keys,randomBytes)){fail(400,"Échange de clé impossible.");return;}
      memcpy(pendingSender,sender,pointSize);attempts=5;
      snprintf(pin,sizeof(pin),"%06lu",(unsigned long)(esp_random()%1000000));
      hex(candidate.keys.check,sizeof(candidate.keys.check),check);
      for(char& ch:check)if(ch>='a' && ch<='f')ch-=('a'-'A');
    }
    send(200,String("{\"peer\":\"")+(sender[0]?publicText(candidate):String())+"\"}");return;
  }
  if(action!="confirm"){fail(400,"Action inconnue.");return;}
  if(!pairingCode()){fail(403,"Le code a expiré. Recommence l’association.");return;}
  if(http->arg("peer")!=(pendingSender[0]?publicText(candidate):String()) || http->arg("code")!=pin){
    if(!--attempts)eraseCandidate();
    fail(403,"Code ou demande incorrects.");return;
  }
  const bool add=pendingSender[0]!=0;
  if(add ? prefs->putBytes(slot,&candidate,sizeof(candidate))!=sizeof(candidate) : !prefs->remove(slot)){
    fail(500,"Enregistrement impossible.");return;
  }
  active=candidate;enabled=add;eraseCandidate();resetDelivery();send(200,"{\"ok\":true}");
}
esp_err_t readHeader(esp_http_client_event_t* event){
  if(event->event_id==HTTP_EVENT_ON_HEADER && !strcasecmp(event->header_key,"Retry-After")){
    char* end=nullptr;long n=strtol(event->header_value,&end,10);
    if(end!=event->header_value && !*end && n>0)result.retry=std::min(n,86400L);
  }
  return ESP_OK;
}
}
const char* pairingCode(){return attempts && millis()-pairingAt<pairMs?pin:nullptr;}
const char* fingerprint(){return pendingSender[0]?check:"EFFACER";}
void begin(WebServer& server,Preferences& settings){
  prefs=&settings;http=&server;
  enabled=prefs->getBytesLength(slot)==sizeof(active) && prefs->getBytes(slot,&active,sizeof(active))==sizeof(active);
  server.on("/api/messages",HTTP_POST,pairing);
  server.on("/api/messages",HTTP_GET,[](){
    send(200,String("{\"paired\":")+(enabled?"true":"false")+",\"peer\":\""+(enabled?publicText(active):String())+"\"}");
  });
}
bool prepare(uint32_t now){
  const time_t epoch=time(nullptr);
  if(!enabled || epoch<1600000000 || (scheduled && int32_t(now-nextPoll)<0))return false;
  // Use the relay's relative cache window, overlapping the preceding request and its cache write.
  const unsigned lookback=polled?std::min(deliveryWindow,(now-previousPoll)/1000U+8):deliveryWindow;
  job={active.keys,active.last,generation,now,lookback};
  result={};return true;
}
void noWorker(uint32_t now){scheduled=true;nextPoll=now+pollMs;}
void fetch(){
  char topic[33],url[144];hex(job.keys.topic,16,topic);
  snprintf(url,sizeof(url),"https://ntfy.sh/espmat-%s/raw?poll=1&since=%us",topic,job.lookbackSeconds);
  esp_http_client_config_t cfg={};cfg.url=url;cfg.crt_bundle_attach=esp_crt_bundle_attach;
  cfg.timeout_ms=4500;cfg.disable_auto_redirect=true;cfg.event_handler=readHeader;
  auto client=esp_http_client_init(&cfg);
  if(!client)return;
  if(esp_http_client_open(client,0)==ESP_OK){
    esp_http_client_fetch_headers(client);
    const int status=esp_http_client_get_status_code(client);
    if(status==429)result.retry=std::max(60U,result.retry);
    if(status==200){
      char chunk[256],line[216];size_t used=0,total=0;bool overflow=false;
      const uint32_t start=millis();
      for(;;){
        int n=esp_http_client_read(client,chunk,sizeof(chunk));
        if(n<=0){result.ok=n==0 && esp_http_client_is_complete_data_received(client);break;}
        total+=n;if(total>16384 || millis()-start>7500)break;
        for(int i=0;i<n;i++){
          if(chunk[i]=='\n'){
            if(!overflow)RemoteEnvelope::open(line,used,job.keys.aes,time(nullptr),std::max(job.last,result.newest.stamp),result.newest);
            used=0;overflow=false;
          }else if(used<sizeof(line))line[used++]=chunk[i];else overflow=true;
        }
      }
      if(result.ok && used && !overflow)RemoteEnvelope::open(line,used,job.keys.aes,time(nullptr),std::max(job.last,result.newest.stamp),result.newest);
    }
  }
  esp_http_client_cleanup(client);
}
void finish(uint32_t now){
  mbedtls_platform_zeroize(&job.keys,sizeof(job.keys));
  if(!enabled || job.generation!=generation)return;
  const time_t epoch=time(nullptr);
  scheduled=true;nextPoll=now+(result.ok?pollMs:1000U*std::max(30U,result.retry));
  if(result.ok){previousPoll=job.started;polled=true;}
  const auto& msg=result.newest;
  if(!RemoteEnvelope::fresh(msg.stamp,epoch,active.last))return;
  Peer updated=active;updated.last=msg.stamp;
  if(prefs->putBytes(slot,&updated,sizeof(updated))!=sizeof(updated))return;
  active.last=msg.stamp;
  notice.show(msg.text,msg.seconds,now);
}
bool render(Retro::Frame& frame,uint32_t now){
  return notice.draw(frame,now);
}
}
