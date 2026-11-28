#include "BoxThemes.h"
#include <fstream>
#include <vector>
#include <iterator>
struct Canvas{
  unsigned char pixels[32][64][3]={};
  void rect(int x,int y,int w,int h,uint32_t c){
    for(int j=std::max(0,y);j<std::min(y+h,32);j++)for(int i=std::max(0,x);i<std::min(x+w,64);i++)
      for(int k=0;k<3;k++)pixels[j][i][k]=uint8_t(c>>(16-8*k));
  }
};
std::vector<uint8_t> asset(const char* name){std::ifstream in(name,std::ios::binary);return {std::istreambuf_iterator<char>(in),{}};}
int main(){
  auto retro=asset("media/retro-radio.bin"),stop=asset("media/dernier11.bin"),alpine=asset("media/col-des-neiges.bin");
  NightBus::Scene street{stop.data(),alpine.data()};Retro::Frame frame;Acacias::View sample;
  sample.line11.seconds=185;sample.corol.seconds=62;sample.lightAt(16*3600);sample.weather=1;
  for(int i=0;i<BoxThemes::count;i++){Canvas c;BoxThemes::paint(c,frame,(BoxThemes::Theme)i,retro.data(),street,sample,16,42,0,6900);fwrite(c.pixels,1,sizeof(c.pixels),stdout);}
}
