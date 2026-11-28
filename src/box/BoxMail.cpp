#include "BoxMail.h"
#include "LetterRecord.h"
#include "RemoteNotice.h"
#include <ArduinoJson.h>
#include <WiFi.h>
#include <esp_http_client.h>
#include <esp_system.h>
#include <sys/time.h>

extern "C" esp_err_t esp_crt_bundle_attach(void*);
namespace BoxMail {
namespace {
using namespace Letters;
constexpr unsigned slots=6, archiveSlots=16, peers=MessagePairing::capacity;
constexpr uint64_t returnRetention=7ULL*24*3600*1000;
using Item=Record<String>;
Item items[slots],archive[archiveSlots];
uint64_t answered[peers]={};
char peerTags[peers][33]={};
struct PeerWork {RemoteEnvelope::Keys keys{}; char tag[33]={};};
struct Known {uint64_t id;unsigned peer;};
struct Incoming {Letter letter;unsigned peer;};
struct Outgoing {uint64_t id,at;unsigned peer;Event state;char reply[maxReply+1];bool ok;};
struct Work {
  PeerWork boxes[peers]; Known known[slots+archiveSlots];unsigned knownCount;
  Outgoing out[slots];unsigned outCount;
  Outgoing past[archiveSlots];unsigned pastCount;
  Query queries[peers];uint64_t answered[peers];
  Incoming in[slots];unsigned inCount,room;
  uint32_t generation,started,lookback;unsigned retry;
  bool complete,overflow;
};
Work work{};
Preferences* prefs; WebServer* http; MessagePairing::Registry* registry; bool (*local)();
uint32_t generation=0,nextAt=0,checkedAt=0;
bool scheduled=false,previous=false;
RemoteMessages::Notice notice;
uint64_t showing=0;String showingOwner;
uint64_t nowMs(){timeval t;gettimeofday(&t,nullptr);return uint64_t(t.tv_sec)*1000+t.tv_usec/1000;}
int entropy(void*,unsigned char* p,size_t n){esp_fill_random(p,n);return 0;}
int peerOf(const String& name){
  for(unsigned i=0;i<peers;i++)if(peerTags[i][0] && name==peerTags[i])return i;
  return -1;
}
String key(unsigned i){return String("letter")+i;}
bool persist(const String& name,const Item& item){
  DynamicJsonDocument doc(1856);
  encodeRecord(item,doc);
  String raw;if(doc.overflowed() || !serializeJson(doc,raw))return false;
  return prefs->putString(name.c_str(),raw)==raw.length();
}
bool save(unsigned i,const Item& item){
  if(!persist(key(i),item))return false;
  items[i]=item;return true;
}
String archiveKey(unsigned i){return String("ack")+i;}
bool remember(const Item& item,uint64_t now){
  int slot=-1;
  for(unsigned i=0;i<archiveSlots;i++){
    const auto& old=archive[i];
    if(old.id==item.id && old.owner==item.owner){if(old.state==item.state)return true;slot=i;break;}
    if(!old.id || (old.until<=now && (slot<0 || old.id<archive[slot].id)))slot=i;
  }
  if(slot<0)return false;
  Item receipt=item;receipt.subject="";receipt.body="";
  if(!persist(archiveKey(slot),receipt))return false;
  archive[slot]=receipt;return true;
}
void removeItem(unsigned i){
  if(prefs->remove(key(i).c_str()))items[i]={};
}
void maintain(uint64_t now){
  for(unsigned i=0;i<archiveSlots;i++){
    auto& old=archive[i];
    if(old.id && (peerOf(old.owner)<0 || now>=old.until+returnRetention)){
      if(prefs->remove(archiveKey(i).c_str()))old={};
    }
  }
  for(unsigned i=0;i<slots;i++){
    auto& m=items[i];if(!m.id)continue;
    if(peerOf(m.owner)<0){removeItem(i);continue;}
    if(now<1600000000000ULL)continue;
    if(now>=m.until+returnRetention || (m.sent && (now>=m.until || m.state!=received) && remember(m,now))){removeItem(i);continue;}
    if(now<m.until)continue;
    if(m.subject.length() || m.body.length()){
      Item clean=m;clean.subject="";clean.body="";save(i,clean);
    }
  }
}
void json(int code,const JsonDocument& doc){
  String result;serializeJson(doc,result);http->sendHeader("Cache-Control","no-store");
  http->send(code,"application/json; charset=utf-8",result);
}
void error(int code,const char* text){StaticJsonDocument<192> doc;doc["error"]=text;json(code,doc);}
bool allowed(bool write){
  if(local() && (!write || http->header("X-Matrix-Control")=="1"))return true;
  error(403,"Ouvre la télécommande sur le Wi-Fi de la boîte.");return false;
}
void list(){
  if(!allowed(false))return;
  const auto now=nowMs();maintain(now);
  DynamicJsonDocument doc(2304);auto a=doc.createNestedArray("messages");
  for(unsigned i=0;i<slots;i++)if(visible(items[i],now)){
    const auto& m=items[i];auto row=a.createNestedObject();row["slot"]=i;row["id"]=m.id;
    row["subject"]=m.subject;row["until"]=m.until;
  }
  doc["now"]=now;json(200,doc);
}
void openOrRead(bool mark){
  if(!allowed(true))return;
  const String slot=http->arg("slot");
  if(slot.length()!=1 || slot[0]<'0' || slot[0]>='0'+slots){error(400,"Message inconnu.");return;}
  const unsigned i=slot[0]-'0';const auto& m=items[i];const auto now=nowMs();
  char id[24];snprintf(id,sizeof(id),"%llu",(unsigned long long)m.id);
  if(!visible(m,now) || http->arg("id")!=id){error(410,"Ce message a été retiré ou a expiré.");return;}
  if(mark){
    String reply=http->arg("reply");reply.trim();
    if(reply.length()>maxReply || !validText((const uint8_t*)reply.c_str(),reply.length())){error(400,"Réponse trop longue ou invalide.");return;}
    Item updated=m;updated.subject="";updated.body="";updated.reply=reply;updated.at=now;
    updated.state=reply.length()?replied:Letters::read;updated.sent=false;
    if(!save(i,updated)){error(507,"Enregistrement impossible. Le message reste disponible.");return;}
    scheduled=false;StaticJsonDocument<64> doc;doc["ok"]=true;json(200,doc);return;
  }
  DynamicJsonDocument doc(1536);doc["subject"]=m.subject;doc["body"]=m.body;doc["until"]=m.until;doc["now"]=now;json(200,doc);
}
bool known(unsigned peer,uint64_t id){
  for(unsigned i=0;i<work.knownCount;i++)if(work.known[i].peer==peer && work.known[i].id==id)return true;
  for(unsigned i=0;i<work.inCount;i++)if(work.in[i].peer==peer && work.in[i].letter.id==id)return true;
  return false;
}
void incoming(const char* line,size_t length){
  const uint64_t now=nowMs();
  for(unsigned i=0;i<peers;i++){
    const auto& box=work.boxes[i];if(!box.tag[0])continue;
    if(length>=3 && !memcmp(line,"Q3.",3)){
      if(openQuery(line,length,box.keys.aes,now,work.queries[i]))return;
      continue;
    }
    Letter letter;
    if(length>=3 && !memcmp(line,"M3.",3)){
      if(!Letters::open(line,length,box.keys.aes,now,letter))continue;
    }else{
      RemoteEnvelope::Message old;
      if(!RemoteEnvelope::open(line,length,box.keys.aes,now/1000,0,old))continue;
      letter.id=old.stamp;letter.until=old.stamp+old.seconds*1000ULL;
      if(letter.until<=now)return;
      memcpy(letter.subject,old.text,strlen(old.text)+1);
    }
    if(known(i,letter.id))return;
    if(work.inCount>=work.room){work.overflow=true;return;}
    work.in[work.inCount++]={letter,i};return;
  }
}
esp_err_t headers(esp_http_client_event_t* e){
  if(e->event_id==HTTP_EVENT_ON_HEADER && !strcasecmp(e->header_key,"Retry-After"))
    work.retry=std::max(work.retry,unsigned(std::min(86400L,std::max(0L,atol(e->header_value)))));
  return ESP_OK;
}
esp_http_client_handle_t connection(const String& url){
  esp_http_client_config_t cfg={};cfg.url=url.c_str();cfg.crt_bundle_attach=esp_crt_bundle_attach;
  cfg.timeout_ms=5000;cfg.disable_auto_redirect=true;cfg.event_handler=headers;return esp_http_client_init(&cfg);
}
bool postReturn(unsigned peer,bool answer,const char* wire){
  const auto& keys=work.boxes[peer].keys;
  uint8_t topics[32];char suffix[33];
  if(!returnTopics(keys.aes,topics))return false;
  MessagePairing::hex(topics+(answer?16:0),16,suffix);
  String url=String("https://ntfy.sh/")+(answer?"espmat-reply-":"espmat-status-")+suffix+"?firebase=no";
  auto client=connection(url);if(!client)return false;
  esp_http_client_set_method(client,HTTP_METHOD_POST);esp_http_client_set_header(client,"Content-Type","text/plain");
  esp_http_client_set_post_field(client,wire,strlen(wire));
  const bool ok=esp_http_client_perform(client)==ESP_OK && esp_http_client_get_status_code(client)==200;
  if(esp_http_client_get_status_code(client)==429)work.retry=std::max(60U,work.retry);
  esp_http_client_cleanup(client);return ok;
}
bool publish(const Outgoing& out){
  char wire[300];
  return receipt(work.boxes[out.peer].keys.aes,out.id,out.state,out.at,out.reply,wire,sizeof(wire),entropy) &&
    postReturn(out.peer,out.state==replied,wire);
}
void answerQueries(){
  for(unsigned i=0;i<peers && !work.retry;i++){
    const auto& q=work.queries[i];if(!q.count || q.stamp<=work.answered[i])continue;
    String batch="S3.";
    for(unsigned j=0;j<work.pastCount;j++){
      const auto& m=work.past[j];if(m.peer!=i || std::find(q.ids,q.ids+q.count,m.id)==q.ids+q.count)continue;
      char wire[300];if(!receipt(work.boxes[i].keys.aes,m.id,m.state,m.at,m.reply,wire,sizeof(wire),entropy))continue;
      if(batch.length()>3)batch+=',';batch+=wire;
    }
    if(batch.length()==3 || postReturn(i,false,batch.c_str()))work.answered[i]=q.stamp;
  }
}
void restore(const String& name,Item& m){
  String raw=prefs->getString(name.c_str(),"");if(!raw.length())return;
  DynamicJsonDocument doc(1856);if(deserializeJson(doc,raw))return;
  decodeRecord(doc,m);
}
void snapshot(Outgoing& e,const Item& m,unsigned peer){
  e.id=m.id;e.at=m.at;e.peer=peer;e.state=m.state;e.ok=false;strlcpy(e.reply,m.reply.c_str(),sizeof(e.reply));
}
}
void changed(){
  memset(answered,0,sizeof(answered));memset(peerTags,0,sizeof(peerTags));
  for(unsigned i=0;i<peers;i++)if(registry->peers[i].sender[0])MessagePairing::hex(registry->peers[i].keys.topic,16,peerTags[i]);
  ++generation;previous=false;scheduled=false;showing=0;notice.clear();maintain(nowMs());
}
void begin(WebServer& server,Preferences& settings,MessagePairing::Registry& associated,bool (*gate)()){
  http=&server;prefs=&settings;registry=&associated;local=gate;
  for(unsigned i=0;i<slots;i++)restore(key(i),items[i]);
  for(unsigned i=0;i<archiveSlots;i++)restore(archiveKey(i),archive[i]);
  changed();server.on("/api/inbox",HTTP_GET,list);
  server.on("/api/inbox/open",HTTP_POST,[](){openOrRead(false);});
  server.on("/api/inbox/read",HTTP_POST,[](){openOrRead(true);});
}
bool prepare(uint32_t now){
  if(!registry->count() || time(nullptr)<1600000000 || (scheduled && int32_t(now-nextAt)<0))return false;
  maintain(nowMs());work.generation=generation;work.started=now;work.knownCount=work.outCount=work.inCount=work.room=work.pastCount=0;
  work.complete=false;work.overflow=false;work.retry=0;
  work.lookback=previous?std::min(3600U,(now-checkedAt)/1000+10):3600;
  for(unsigned i=0;i<peers;i++){
    work.queries[i]={};work.answered[i]=answered[i];work.boxes[i].tag[0]=0;if(!registry->peers[i].sender[0])continue;
    work.boxes[i].keys=registry->peers[i].keys;
    MessagePairing::hex(work.boxes[i].keys.topic,16,work.boxes[i].tag);
  }
  const auto epoch=nowMs();
  for(const auto& m:archive){
    if(!m.id)continue;
    const int p=peerOf(m.owner);if(p<0)continue;
    if(epoch<m.until)work.known[work.knownCount++]={m.id,unsigned(p)};
    snapshot(work.past[work.pastCount++],m,p);
  }
  for(const auto& m:items){
    if(!m.id){++work.room;continue;}
    const int p=peerOf(m.owner);if(p<0)continue;
    work.known[work.knownCount++]={m.id,unsigned(p)};
    if(!m.sent){
      snapshot(work.out[work.outCount++],m,p);
    }
  }
  return true;
}
void fetch(){
  for(unsigned i=0;i<work.outCount && !work.retry;i++)work.out[i].ok=publish(work.out[i]);
  if(work.retry)return;
  String url="https://ntfy.sh/";
  for(const auto& box:work.boxes)if(box.tag[0]){if(!url.endsWith("/"))url+=',';url+="espmat-";url+=box.tag;}
  url+="/raw?poll=1&since=";url+=work.lookback;url+='s';
  auto client=connection(url);if(!client)return;
  if(esp_http_client_open(client,0)==ESP_OK){
    esp_http_client_fetch_headers(client);
    if(esp_http_client_get_status_code(client)==429)work.retry=std::max(60U,work.retry);
    if(esp_http_client_get_status_code(client)==200){
      char chunk[384],line[maxWire];size_t used=0,total=0;bool skip=false;const auto started=millis();
      while(millis()-started<9000 && total<262144){
        const int n=esp_http_client_read(client,chunk,sizeof(chunk));
        if(n<=0){work.complete=n==0 && esp_http_client_is_complete_data_received(client);break;}
        total+=n;
        for(int j=0;j<n;j++){
          if(chunk[j]=='\n'){if(!skip && used)incoming(line,used);used=0;skip=false;}
          else if(used<sizeof(line))line[used++]=chunk[j];else skip=true;
        }
      }
      if(work.complete && !skip && used)incoming(line,used);
    }
  }
  esp_http_client_cleanup(client);answerQueries();
}
void noWorker(uint32_t now){scheduled=true;nextAt=now+16000;}
void finish(uint32_t now){
  if(work.generation!=generation)return;
  memcpy(answered,work.answered,sizeof(answered));
  bool saved=true;const uint64_t epoch=nowMs();
  for(unsigned i=0;i<work.outCount;i++){
    const auto& e=work.out[i];if(!e.ok)continue;
    for(unsigned n=0;n<slots;n++)if(items[n].id==e.id && items[n].owner==work.boxes[e.peer].tag && items[n].state==e.state){
      Item done=items[n];done.sent=true;save(n,done);break;
    }
  }
  for(unsigned i=0;i<work.inCount;i++){
    const auto& in=work.in[i];
    if(epoch>=in.letter.until)continue;
    unsigned n=0;while(n<slots && items[n].id)++n;
    if(n==slots){saved=false;break;}
    Item m;m.id=in.letter.id;m.until=in.letter.until;m.at=epoch;m.owner=work.boxes[in.peer].tag;
    m.subject=in.letter.subject;m.body=in.letter.body;saved=save(n,m) && saved;
  }
  if(work.complete && !work.overflow && saved){previous=true;checkedAt=work.started;}
  scheduled=true;
  nextAt=now+(work.retry?work.retry*1000U:work.inCount && saved?150U:work.complete || !work.room?6000U:16000U);
}
bool render(Retro::Frame& frame,uint32_t tick){
  const auto now=nowMs();static uint32_t swept=0;
  if(tick-swept>=1000){swept=tick;maintain(now);}
  const Item* newest=nullptr;
  for(const auto& m:items)if(visible(m,now) && (!newest || m.id>newest->id))newest=&m;
  if(!newest){showing=0;notice.clear();return false;}
  if(showing!=newest->id || showingOwner!=newest->owner){
    showing=newest->id;showingOwner=newest->owner;notice.show(newest->subject.c_str(),(newest->until-now+999)/1000,tick,true);
  }
  return notice.draw(frame,tick);
}
}
