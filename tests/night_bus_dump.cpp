#include "Display.h"
#include <cassert>
#include <fstream>
#include <iostream>
#include <iterator>
#include <vector>

struct Canvas {
  uint32_t pixels[64*32]{};
  void rect(int x,int y,int w,int h,uint32_t color) {
    assert(x>=0 && y>=0 && x+w<=64 && y+h<=32);
    for(int row=y;row<y+h;++row)std::fill_n(pixels+64*row+x,w,color);
  }
};
int main(int argc,char** argv) {
  std::ifstream file("media/dernier11.bin",std::ios::binary);
  std::vector<uint8_t> data{std::istreambuf_iterator<char>(file),{}};
  assert(data.size()>6 && !memcmp(data.data(),"AC13",4));
  std::ifstream artwork("media/street-designs.bin",std::ios::binary);
  std::vector<uint8_t> designs{std::istreambuf_iterator<char>(artwork),{}};
  assert(designs.size()>21 && !memcmp(designs.data(),"KD01",4) && designs[4]==7);
  assert(NightBus::Scene::word(designs.data()+19)==designs.size());
  NightBus::Scene street{data.data(),designs.data()};
  assert(NightBus::busFront(-1)==-1 && NightBus::busFront(1201)==-1);
  for(int seconds=1200;seconds>0;--seconds)assert(NightBus::busFront(seconds-1)>=NightBus::busFront(seconds));
  const bool example=argc>=2 && std::string(argv[1])=="--examples";
  const int choice=example && argc==3 ? std::stoi(argv[2]) : 0;
  assert(choice>=0 && choice<=7);
  const int codes[]={-1,0,1,2,3,45,61,73,95};
  const int waits[]={-1,-1,35940,3600,1201,1200,901,600,301,150,100,35,1,0,0};
  Display::Model m;
  m.palette=0;m.layout=NightBus::clockLayout;
  const int frames=example?224:567;
  for(int sample=0;sample<(example?frames:frames*8);++sample) {
    const int i=sample%frames;
    m.stop.design=example?choice:sample/frames;
    auto& s=m.stop.line11;auto& c1=m.stop.corol;
    m.tick=example?i*300U:uint32_t(i*7919U);
    m.motion=example?1:(i/9)%3;
    m.stop.simulated=!example && i%5==0;
    if(example){
      const int hours[]={2,7,10,12,15,17,21},minutes[]={11,55,26,21,8,2,46};
      const int forecast[]={73,0,2,0,0,0,61};
      const int part=i/32,f=i%32;
      m.hour=hours[part];m.minute=minutes[part]+f/12;
      m.stop.sun.rise=7*3600+55*60;m.stop.sun.set=17*3600+2*60;
      m.stop.lightAt(m.hour*3600+m.minute*60);m.stop.weather=forecast[part];
      const bool closed=part==0 || part==6;
      s.seconds=closed?-1:part==4?std::max(0,420-16*f):1200-14*f;
      c1.seconds=closed?-1:part==1?std::max(0,450-16*f):1650-12*f;
      s.atStop=s.seconds==0;c1.atStop=c1.seconds==0;
      s.service=closed?Acacias::Service::Overnight:Acacias::Service::Realtime;
      c1.service=closed?Acacias::Service::Overnight:Acacias::Service::Timetable;
    }else{
      m.hour=i==0?-1:i%2?20:21;m.minute=i%2?59:0;
      m.stop.daylight=(i/15)%3-1;m.stop.weather=codes[(i/45+i)%9];
      m.stop.phase=Acacias::Light((i/9)%7);
      s.seconds=waits[i%15];s.atStop=i%15==14;s.departureMinute=365;
      s.service=i%15==0?Acacias::Service::Unknown:i%15==1?Acacias::Service::NoService:
                i%3?Acacias::Service::Realtime:Acacias::Service::Timetable;
      c1.seconds=waits[(i*7+i/15)%15];c1.atStop=c1.seconds==0 && i%2;c1.departureMinute=383;
      c1.service=c1.seconds<0?Acacias::Service::Unknown:i%5?Acacias::Service::Realtime:Acacias::Service::Timetable;
    }
    Canvas frame,clock;
    Display::Painter<Canvas>(frame).render(m,&street);
    char time[8]="--:--";
    if(m.hour>=0)snprintf(time,sizeof(time),"%02d:%02d",m.hour,m.minute);
    const bool dim=m.hour>=0 && m.motion && m.tick%1000>=500;
    const uint32_t digits=dim?0xc0b29d:0xffedd1;
    Display::Painter<Canvas>(clock).shelterClock(time,digits,dim);
    for(int y=9;y<16;++y)for(int x=3;x<28;++x){
      const int index=64*y+x;
      assert((frame.pixels[index]==digits)==(clock.pixels[index]==digits));
    }
    if(example){
      for(auto rgb:frame.pixels){std::cout.put(char(rgb>>16));std::cout.put(char(rgb>>8));std::cout.put(char(rgb));}
    }else{
      uint32_t hash=2166136261u;
      for(auto pixel:frame.pixels)hash=(hash^pixel)*16777619u;
      std::cout<<m.hour<<' '<<m.minute<<' '<<m.motion<<' '<<m.tick<<' '<<m.stop.daylight<<' '
               <<m.stop.weather<<' '<<s.seconds<<' '<<s.atStop<<' '<<Acacias::name(s.service)<<' '
               <<c1.seconds<<' '<<c1.atStop<<' '<<Acacias::name(c1.service)<<' '<<m.stop.simulated<<' '<<int(m.stop.phase)<<' '<<int(m.stop.design)<<' '<<hash<<'\n';
    }
  }
}
