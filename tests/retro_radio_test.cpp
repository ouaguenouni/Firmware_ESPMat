#include "RetroDisplay.h"
#include "SpotifyPlayback.h"
#include <cassert>
#include <fstream>
#include <iterator>
#include <vector>
using SpotifyPlayback::Kind;
int main(){
  StaticJsonDocument<768> doc;
  assert(SpotifyPlayback::classify(204,doc)==Kind::Idle);
  assert(SpotifyPlayback::classify(200,doc)==Kind::Invalid);
  doc["is_playing"]=true;doc["currently_playing_type"]="track";doc["item"]["type"]="track";doc["item"]["name"]="Été";
  assert(SpotifyPlayback::classify(200,doc)==Kind::Track);
  doc["is_playing"]=false;assert(SpotifyPlayback::classify(200,doc)==Kind::Idle);
  doc["is_playing"]=true;doc["currently_playing_type"]="ad";assert(SpotifyPlayback::classify(200,doc)==Kind::Idle);
  doc["currently_playing_type"]="episode";assert(SpotifyPlayback::classify(200,doc)==Kind::Idle);
  doc["currently_playing_type"]="track";doc["item"]=nullptr;assert(SpotifyPlayback::classify(200,doc)==Kind::Idle);
  for(int http:{401,403,429,503})assert(SpotifyPlayback::classify(http,doc)==Kind::Invalid);
  assert(SpotifyPlayback::fresh(true,7000,0xfffffff0u,1000,180000));
  assert(!SpotifyPlayback::fresh(true,30000,0,0,180000));
  assert(!SpotifyPlayback::fresh(true,8100,0,179990,180000));
  assert(!SpotifyPlayback::fresh(false,0,0,0,0));
  std::ifstream stream("media/retro-radio.bin",std::ios::binary);
  std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(stream),{}};
  assert(bytes.size()>1076 && !memcmp(bytes.data(),"RET1",4));
  Retro::Frame frame;
  for(int s=0;s<3;s++){
    const unsigned desc=Retro::u32(bytes.data()+4+s*4);
    assert(desc+1076<=bytes.size());const unsigned n=Retro::u16(bytes.data()+desc);assert(n);
    assert(desc+1076+28*n<=bytes.size());
    for(unsigned j=0;j<n*7;j++){
      const unsigned p=Retro::u32(bytes.data()+desc+1076+j*4);assert(p+2<=bytes.size());
      const unsigned count=Retro::u16(bytes.data()+p);assert(p+2+2*count<=bytes.size());
      for(unsigned i=0;i<count;i++)assert((Retro::u16(bytes.data()+p+2+i*2)>>4)<2048);
    }
  }
  for(int s=0;s<2;s++)for(int c1:{-1,0,15,222,6000})for(int eleven:{-1,0,35,496})
    for(unsigned tick:{0u,3901u,8900u}){
      frame.buses(bytes.data(),s,tick,true,"18:42",c1,eleven);
      fwrite(frame.data,1,sizeof(frame.data),stdout);
    }
  frame.song(bytes.data(),2400,true,"BLUE TRAIN","JOHN COLTRANE",2000,42000,180000);
  auto first=frame;
  frame.song(bytes.data(),2400,true,"TAKE FIVE","DAVE BRUBECK",2000,42000,180000);
  assert(memcmp(first.data,frame.data,sizeof(frame.data)));
  auto pixel=[&](int x,int y){unsigned i=y*64+x;return i%2?frame.data[48+i/2]&15:frame.data[48+i/2]>>4;};
  assert(pixel(37,28)==6 && pixel(60,28)!=6);
}
