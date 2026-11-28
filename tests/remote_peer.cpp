#include "RemoteEnvelope.h"
#include "MessagePairing.h"
#include "RemoteNotice.h"
#include "LetterRecord.h"
#include <sstream>
#include <cassert>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>
#include <map>
#include <vector>

struct PreferencesFixture {
  std::map<std::string,std::vector<uint8_t>> records;
  bool isKey(const char* key) const { return records.count(key); }
  void remove(const char* key) { records.erase(key); }
  size_t getBytesLength(const char* key) const { return records.at(key).size(); }
  size_t getBytes(const char* key,void* out,size_t n) const {
    const auto& bytes=records.at(key);
    assert(bytes.size()==n);memcpy(out,bytes.data(),n);return n;
  }
};
static void pairingRules(){
  using namespace MessagePairing;
  const uint32_t station=0xc0a80155,mask=0xffffff00,client=0xc0a80176,router=0xc0a80101;
  assert(onLan(station,mask,station,client,router));
  for(uint32_t outside:{0u,0xc0a80276u,0xc0a801ffu,0xc0a80100u,router,station})
    assert(!onLan(station,mask,station,outside,router));
  assert(!onLan(station,mask,0xc0a80401,client,router)); // Wi-Fi setup AP interface
  assert(!onLan(station,0,station,client,router));
  Session session;session.stage=Stage::invited;session.owner=client;session.station=station;
  session.since=0xfffffff0;strcpy(session.token,"0123456789abcdef0123456789abcdef");
  assert(session.matches(client,station,session.since+500,session.token));
  assert(!session.matches(client+1,station,session.since+500,session.token));
  assert(!session.matches(client,station+1,session.since+500,session.token));
  assert(!session.matches(client,station,session.since+lifetime,session.token));
  assert(!session.matches(client,station,session.since,"stale"));
  PreferencesFixture storage;storage.records[legacyKey]={4,1,2};
  Registry registry{};load(storage,registry);
  assert(!storage.isKey(legacyKey) && registry.count()==0);
  for(unsigned i=0;i<capacity;i++){
    uint8_t point[pointSize]={4};point[1]=i;
    assert(registry.indexFor(point)==int(i));memcpy(registry.peers[i].sender,point,pointSize);
    registry.peers[i].last=1234+i;
  }
  uint8_t extra[pointSize]={4,99};assert(registry.indexFor(extra)==-1);
  assert(registry.indexFor(registry.peers[1].sender)==1);
  const auto* bytes=reinterpret_cast<const uint8_t*>(&registry);
  storage.records[storageKey]={bytes,bytes+sizeof(registry)};
  Registry reboot{};load(storage,reboot);
  assert(reboot.count()==capacity && !memcmp(&registry,&reboot,sizeof(registry)));
  storage.remove(storageKey);load(storage,reboot);assert(!reboot.count());
}

// Native recipient used by the CLI interoperability test. Never touches the user's keys.
static int randomBytes(void*,unsigned char* bytes,size_t n){
  static std::ifstream source("/dev/urandom",std::ios::binary);
  return source.read(reinterpret_cast<char*>(bytes),n)?0:-1;
}
static void rebootDuringLetter(){
  using namespace Letters;
  Record<std::string> original,restored;
  original.id=1700000000123ULL;original.until=original.id+3600000;original.at=original.id+900;
  original.owner="fake-local-pair";original.subject="Bonjour";original.body="Deux lignes\nà lire.";
  DynamicJsonDocument saved(1856);encodeRecord(original,saved);
  std::string raw;serializeJson(saved,raw);DynamicJsonDocument loaded(1856);
  assert(!deserializeJson(loaded,raw) && decodeRecord(loaded,restored));
  assert(restored.subject==original.subject && restored.body==original.body && restored.until==original.until);
  assert(!visible(restored,0) && visible(restored,original.until-1) && !visible(restored,original.until));
  restored.state=replied;restored.subject.clear();restored.body.clear();restored.reply="Entendu !";
  saved.clear();encodeRecord(restored,saved);raw.clear();serializeJson(saved,raw);
  assert(raw.find(original.body)==std::string::npos && raw.find("Bonjour")==std::string::npos);
  loaded.clear();assert(!deserializeJson(loaded,raw) && decodeRecord(loaded,restored));
  assert(!visible(restored,original.at) && restored.reply=="Entendu !" && !restored.sent);
  loaded["until"]=original.until+1;assert(!decodeRecord(loaded,restored));
}
int main(int argc,char** argv){
  pairingRules();rebootDuringLetter();
  RemoteMessages::Notice notice;
  Retro::Frame display;
  constexpr uint32_t late=0xfffffff0U;
  assert(!notice.draw(display,late));
  notice.show("À table !",20,late);
  assert(notice.draw(display,late+19999));
  assert(!notice.draw(display,late+20000));
  notice.show("La première page de ce message laisse la place à une seconde page entièrement différente.",10,0);
  assert(notice.draw(display,0));
  const auto first=display;
  assert(notice.draw(display,9999) && memcmp(first.data,display.data,sizeof(display.data)));
  assert(!notice.draw(display,10000));
  using namespace RemoteEnvelope;
  uint8_t sender[pointSize],radio[pointSize],encoded[96]={};Keys keys;
  std::string input;size_t n=0;
  if(argc!=2 || !std::getline(std::cin,input) || !sshPoint(input.c_str(),sender) ||
     !exchange(sender,radio,keys,randomBytes) || mbedtls_base64_encode(encoded,sizeof(encoded),&n,radio,pointSize))return 1;
  std::cout<<encoded<<" ";
  for(auto byte:keys.check)std::printf("%02X",byte);
  char proof[65],receipt[65];
  constexpr char token[]="0123456789abcdef0123456789abcdef";
  assert(MessagePairing::tag(keys,token,"057921",proof) && MessagePairing::tag(keys,token,nullptr,receipt));
  std::cout<<" "<<proof<<" "<<receipt<<std::endl;
  const uint64_t now=std::stoull(argv[1]);Message last;
  while(std::getline(std::cin,input)){
    if(input=="TOPICS"){
      uint8_t pair[32];char topic[65];assert(Letters::returnTopics(keys.aes,pair));MessagePairing::hex(pair,32,topic);
      std::cout<<topic<<std::endl;continue;
    }
    if(input.compare(0,4,"ACK ")==0){
      std::istringstream fields(input.substr(4));uint64_t id,at;int kind;fields>>id>>kind>>at;
      std::string reply;std::getline(fields,reply);if(!reply.empty())reply.erase(0,1);char wire[300];
      const bool ok=Letters::receipt(keys.aes,id,Letters::Event(kind),at,reply.c_str(),wire,sizeof(wire),randomBytes);
      std::cout<<(ok?wire:"-")<<std::endl;continue;
    }
    uint64_t instant=now*1000;
    if(input.compare(0,3,"AT ")==0){
      const size_t end=input.find(' ',3);instant=std::stoull(input.substr(3,end-3));input.erase(0,end+1);
    }
    if(input.compare(0,3,"Q3.")==0){
      Letters::Query q;
      if(!Letters::openQuery(input.data(),input.size(),keys.aes,instant,q)){std::cout<<"-"<<std::endl;continue;}
      std::cout<<q.stamp;for(unsigned i=0;i<q.count;i++)std::cout<<" "<<q.ids[i];std::cout<<std::endl;continue;
    }
    if(input.compare(0,3,"M3.")==0){
      Letters::Letter letter;
      if(!Letters::open(input.data(),input.size(),keys.aes,instant,letter)){std::cout<<"-"<<std::endl;continue;}
      std::cout<<(letter.until-letter.id)/1000<<" "<<letter.subject;
      if(letter.body[0]){
        unsigned char packed[1220]={};size_t length=0;
        assert(!mbedtls_base64_encode(packed,sizeof(packed),&length,(const uint8_t*)letter.body,strlen(letter.body)));
        std::cout<<" |"<<packed;
      }
      std::cout<<std::endl;continue;
    }
    if(open(input.data(),input.size(),keys.aes,now,last.stamp,last))
      std::cout<<last.seconds<<" "<<last.text<<std::endl;
    else std::cout<<"-"<<std::endl;
  }
}
