#include "RemoteEnvelope.h"
#include "MessagePairing.h"
#include "RemoteNotice.h"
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
int main(int argc,char** argv){
  pairingRules();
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
    if(open(input.data(),input.size(),keys.aes,now,last.stamp,last))
      std::cout<<last.seconds<<" "<<last.text<<std::endl;
    else std::cout<<"-"<<std::endl;
  }
}
