#include "RetroDisplay.h"
#include "SpotifyPlayback.h"
#include <cassert>
#include <fstream>
#include <iterator>
#include <vector>
using SpotifyPlayback::Kind;

static int ink(const Retro::Frame& frame,int x,int y){
  const auto pair=frame.data[48+(y*64+x)/2];
  return x%2?pair&15:pair>>4;
}
static void changesWithin(const Retro::Frame& a,const Retro::Frame& b,int left,int top,int right,int bottom){
  bool changed=false;
  for(int y=0;y<32;++y)for(int x=0;x<64;++x)if(ink(a,x,y)!=ink(b,x,y)){
    assert(x>=left && x<right && y>=top && y<bottom);
    changed=true;
  }
  assert(changed);
}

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
  const auto song=[&](const char* title,const char* artist,unsigned position,unsigned tick=0,bool motion=true){
    Retro::Frame result;
    result.song(bytes.data(),tick,motion,title,artist,2000,position,180000);
    return result;
  };
  const auto playing=song("BLUE TRAIN","JOHN COLTRANE",42000);
  changesWithin(playing,song("TAKE FIVE","JOHN COLTRANE",42000),36,6,63,10);
  changesWithin(playing,song("BLUE TRAIN","",42000),36,21,63,25);
  // Both timestamps have the same progress-bar length. Only the timer may change.
  changesWithin(playing,song("BLUE TRAIN","JOHN COLTRANE",43000),36,12,63,16);
  assert(ink(playing,36,12)==13 && ink(playing,37,28)==6 && ink(playing,60,28)!=6);
  changesWithin(playing,song("BLUE TRAIN","JOHN COLTRANE",42000,400),0,0,34,32);
  const auto still=song("BLUE TRAIN","JOHN COLTRANE",42000,400,false);
  assert(!memcmp(playing.data,still.data,sizeof(playing.data)));
}
