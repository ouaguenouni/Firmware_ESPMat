#include "RemoteMessages.h"
#include "MessagePairing.h"
#include "RemoteNotice.h"
#ifdef ESPMAT_BOX
#include "BoxMail.h"
#endif
#include <WiFi.h>
#include <esp_http_client.h>
#include <esp_system.h>
#include <time.h>

extern "C" esp_err_t esp_crt_bundle_attach(void*);
namespace RemoteMessages {
namespace {
using namespace MessagePairing;
constexpr unsigned pollMs=6000;
constexpr unsigned workerRetryMs=16000;
Preferences* prefs;
WebServer* http;
Registry active{};
Peer candidate{};
Session session;
uint8_t attempts=0;
char pin[7]={}, check[7]={}, acceptedProof[65]={}, receipt[65]={};
uint32_t generation=0,nextPoll=0,previousPoll=0,lastInvite=0;
bool scheduled=false,polled=false,issued=false;
Notice notice;

struct Mailbox { Keys keys; uint64_t last; };
struct Poll { Mailbox boxes[capacity]; bool used[capacity]; uint32_t generation,started,lookbackSeconds; } job;
struct Reply { Message newest; uint64_t seen[capacity]; bool ok=false; unsigned retry=0; } result;

String publicText(const uint8_t* point){
  uint8_t out[92]={};size_t n=0;
  if(mbedtls_base64_encode(out,sizeof(out),&n,point,pointSize))return "";
  return String(reinterpret_cast<const char*>(out));
}
void send(int status,const String& body){
  http->sendHeader("Cache-Control","no-store");http->send(status,"application/json; charset=utf-8",body);
}
void fail(int status,const char* text){send(status,String("{\"error\":\"")+text+"\"}");}
uint32_t address(IPAddress ip){
  return uint32_t(ip[0])<<24 | uint32_t(ip[1])<<16 | uint32_t(ip[2])<<8 | ip[3];
}
bool localAccess(){
  const IPAddress station=WiFi.localIP();
  const auto client=http->client();
  if(!WiFi.isConnected() || !onLan(address(station),address(WiFi.subnetMask()),
      address(client.localIP()),address(client.remoteIP()),address(WiFi.gatewayIP())))return false;
  String host=http->hostHeader();host.toLowerCase();
  const String origin=http->header("Origin");
  if(origin.length() && !origin.equalsIgnoreCase(String("http://")+host))return false;
  if(host.endsWith(":80"))host.remove(host.length()-3);
  const char* name=WiFi.getHostname();
  return host==station.toString() || (name && host.equalsIgnoreCase(String(name)+".local"));
}
void clearSession(){
  session={};attempts=0;
  mbedtls_platform_zeroize(&candidate,sizeof(candidate));
  mbedtls_platform_zeroize(pin,sizeof(pin));
  mbedtls_platform_zeroize(acceptedProof,sizeof(acceptedProof));
  mbedtls_platform_zeroize(receipt,sizeof(receipt));
}
int randomBytes(void*,unsigned char* bytes,size_t n){esp_fill_random(bytes,n);return 0;}
void resetDelivery(){
#ifdef ESPMAT_BOX
  BoxMail::changed();
#else
  ++generation;scheduled=false;polled=false;notice.clear();
#endif
}
void showPin(){
  attempts=5;
  snprintf(pin,sizeof(pin),"%06lu",(unsigned long)(esp_random()%1000000));
}
void invite(bool removing,uint32_t client,uint32_t station,uint32_t now){
  if(removing && !active.count()){send(200,"{\"count\":0}");return;}
  if(session.live(now) && session.stage!=Stage::accepted && session.owner!=client){
    fail(409,"Une association est en cours. Réessaie dans trois minutes.");return;
  }
  if(issued && now-lastInvite<4000){fail(429,"Patiente quelques secondes, puis réessaie.");return;}
  clearSession();
  issued=true;lastInvite=now;
  uint8_t bytes[16];esp_fill_random(bytes,sizeof(bytes));hex(bytes,sizeof(bytes),session.token);
  session.owner=client;session.station=station;session.since=now;
  session.stage=removing?Stage::removing:Stage::invited;
  if(removing)showPin();
  send(200,String("{\"token\":\"")+session.token+"\"}");
}
void startPair(){
  uint8_t sender[pointSize];
  if(!sshPoint(http->arg("public").c_str(),sender)){fail(400,"Clé de l’appareil invalide.");return;}
  if(session.stage==Stage::adding && !memcmp(sender,candidate.sender,pointSize)){
    send(200,String("{\"peer\":\"")+publicText(candidate.receiver)+"\"}");return;
  }
  if(session.stage!=Stage::invited){fail(409,"Recommence depuis les réglages locaux.");return;}
  if(active.indexFor(sender)<0){fail(409,"Quatre appareils sont déjà associés.");return;}
  if(!exchange(sender,candidate.receiver,candidate.keys,randomBytes)){fail(400,"Échange de clé impossible.");return;}
  memcpy(candidate.sender,sender,pointSize);
  hex(candidate.keys.check,sizeof(candidate.keys.check),check);
  for(char& ch:check)if(ch>='a' && ch<='f')ch-=('a'-'A');
  session.stage=Stage::adding;showPin();
  send(200,String("{\"peer\":\"")+publicText(candidate.receiver)+"\"}");
}
void badCode(){
  if(!--attempts){clearSession();fail(403,"Trop d’essais. Recommence depuis les réglages locaux.");return;}
  send(403,R"({"reason":"code","error":"Code incorrect. Relis les six chiffres sur la matrice."})");
}
void confirmPair(){
  const String proof=http->arg("proof");
  if(session.stage==Stage::accepted && equal(acceptedProof,proof.c_str(),64)){
    send(200,String("{\"receipt\":\"")+receipt+"\"}");return;
  }
  if(session.stage!=Stage::adding){fail(409,"Recommence depuis les réglages locaux.");return;}
  char expected[65];
  if(!tag(candidate.keys,session.token,pin,expected)){fail(500,"Vérification impossible.");return;}
  if(!equal(expected,proof.c_str(),64)){badCode();return;}
  const int index=active.indexFor(candidate.sender);
  if(index<0){fail(409,"Quatre appareils sont déjà associés.");return;}
  if(!tag(candidate.keys,session.token,nullptr,receipt)){fail(500,"Confirmation impossible.");return;}
  Registry updated=active;updated.peers[index]=candidate;
  if(prefs->putBytes(storageKey,&updated,sizeof(updated))!=sizeof(updated)){fail(500,"Enregistrement impossible.");return;}
  active=updated;resetDelivery();
  memcpy(acceptedProof,expected,sizeof(expected));session.stage=Stage::accepted;attempts=0;
  mbedtls_platform_zeroize(&candidate,sizeof(candidate));mbedtls_platform_zeroize(pin,sizeof(pin));
  send(200,String("{\"receipt\":\"")+receipt+"\"}");
}
void pairing(){
  if(http->header("X-Matrix-Control")!="1" || !localAccess()){
    fail(403,"Connecte cet appareil au Wi-Fi de la matrice et ouvre son adresse locale.");return;
  }
  const auto action=http->arg("action");
  const uint32_t client=address(http->client().remoteIP()), station=address(WiFi.localIP()), now=millis();
  if(action=="invite" || action=="remove"){invite(action=="remove",client,station,now);return;}
  if(!session.matches(client,station,now,http->arg("token").c_str())){
    fail(403,"Invitation expirée ou réseau différent. Recommence sur le Wi-Fi de la matrice.");return;
  }
  if(action=="start"){startPair();return;}
  if(action=="confirm"){confirmPair();return;}
  if(action=="revoke" && session.stage==Stage::removing){
    if(!equal(pin,http->arg("code").c_str(),6)){badCode();return;}
    if(!prefs->remove(storageKey)){fail(500,"Effacement impossible.");return;}
    active={};clearSession();resetDelivery();send(200,"{\"count\":0}");return;
  }
  fail(400,"Action inconnue.");
}
#ifndef ESPMAT_BOX
void readMessage(const char* line,size_t length){
  Message message;
  for(unsigned i=0;i<capacity;i++){
    if(!job.used[i])continue;
    const auto& box=job.boxes[i];
    if(RemoteEnvelope::open(line,length,box.keys.aes,time(nullptr),std::max(box.last,result.seen[i]),message)){
      result.seen[i]=message.stamp;
      if(message.stamp>=result.newest.stamp)result.newest=message;
      return;
    }
  }
}
esp_err_t readHeader(esp_http_client_event_t* event){
  if(event->event_id==HTTP_EVENT_ON_HEADER && !strcasecmp(event->header_key,"Retry-After")){
    char* end=nullptr;long n=strtol(event->header_value,&end,10);
    if(end!=event->header_value && !*end && n>0)result.retry=std::min(n,86400L);
  }
  return ESP_OK;
}
#endif
}
const char* pairingCode(){
  if(session.stage==Stage::idle)return nullptr;
  if(!session.live(millis()) || !WiFi.isConnected() || session.station!=address(WiFi.localIP())){
    clearSession();return nullptr;
  }
  return attempts?pin:nullptr;
}
const char* fingerprint(){return session.stage==Stage::removing?"EFFACER":check;}
void begin(WebServer& server,Preferences& settings){
  prefs=&settings;http=&server;MessagePairing::load(settings,active);
#ifdef ESPMAT_BOX
  BoxMail::begin(server,settings,active,localAccess);
#endif
  server.on("/api/messages",HTTP_POST,pairing);
  server.on("/api/messages",HTTP_GET,[](){
    if(!localAccess()){fail(403,"Ouvre les réglages sur le Wi-Fi de la matrice.");return;}
    send(200,String("{\"count\":")+active.count()+",\"capacity\":"+capacity+"}");
  });
}
#ifdef ESPMAT_BOX
bool prepare(uint32_t now){return BoxMail::prepare(now);}
void fetch(){BoxMail::fetch();}
void finish(uint32_t now){BoxMail::finish(now);}
void noWorker(uint32_t now){BoxMail::noWorker(now);}
bool render(Retro::Frame& frame,uint32_t now){return BoxMail::render(frame,now);}
#else
bool prepare(uint32_t now){
  if(!active.count() || time(nullptr)<1600000000 || (scheduled && int32_t(now-nextPoll)<0))return false;
  job.generation=generation;job.started=now;
  job.lookbackSeconds=polled?std::min(deliveryWindow,(now-previousPoll)/1000U+8):deliveryWindow;
  for(unsigned i=0;i<capacity;i++){
    const auto& peer=active.peers[i];
    job.used[i]=peer.sender[0]!=0;
    job.boxes[i]={peer.keys,peer.last};
  }
  result={};return true;
}
void noWorker(uint32_t now){scheduled=true;nextPoll=now+workerRetryMs;}
void fetch(){
  String url="https://ntfy.sh/";
  for(unsigned i=0;i<capacity;i++)if(job.used[i]){
    char topic[33];hex(job.boxes[i].keys.topic,16,topic);
    if(!url.endsWith("/"))url+=',';
    url+="espmat-";url+=topic;
  }
  url+="/raw?poll=1&since=";url+=job.lookbackSeconds;url+='s';
  esp_http_client_config_t cfg={};cfg.url=url.c_str();cfg.crt_bundle_attach=esp_crt_bundle_attach;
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
            if(!overflow)readMessage(line,used);
            used=0;overflow=false;
          }else if(used<sizeof(line))line[used++]=chunk[i];else overflow=true;
        }
      }
      if(result.ok && used && !overflow)readMessage(line,used);
    }
  }
  esp_http_client_cleanup(client);
}
void finish(uint32_t now){
  mbedtls_platform_zeroize(job.boxes,sizeof(job.boxes));
  if(!active.count() || job.generation!=generation)return;
  const time_t epoch=time(nullptr);
  scheduled=true;nextPoll=now+(result.ok?pollMs:1000U*std::max(30U,result.retry));
  if(result.ok){previousPoll=job.started;polled=true;}
  const auto& msg=result.newest;
  if(!result.ok || !RemoteEnvelope::fresh(msg.stamp,epoch,0))return;
  Registry updated=active;
  for(unsigned i=0;i<capacity;i++)updated.peers[i].last=std::max(updated.peers[i].last,result.seen[i]);
  if(prefs->putBytes(storageKey,&updated,sizeof(updated))!=sizeof(updated))return;
  active=updated;
  notice.show(msg.text,msg.seconds,now);
}
bool render(Retro::Frame& frame,uint32_t now){
  return notice.draw(frame,now);
}
#endif
}
