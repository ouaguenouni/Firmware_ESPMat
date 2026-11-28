#include "RemoteEnvelope.h"
#include "RemoteNotice.h"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>

// Native recipient used by the CLI interoperability test. Never touches the user's keys.
static int randomBytes(void*,unsigned char* bytes,size_t n){
  static std::ifstream source("/dev/urandom",std::ios::binary);
  return source.read(reinterpret_cast<char*>(bytes),n)?0:-1;
}
int main(int argc,char** argv){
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
  std::cout<<std::endl;
  const uint64_t now=std::stoull(argv[1]);Message last;
  while(std::getline(std::cin,input)){
    if(open(input.data(),input.size(),keys.aes,now,last.stamp,last))
      std::cout<<last.seconds<<" "<<last.text<<std::endl;
    else std::cout<<"-"<<std::endl;
  }
}
