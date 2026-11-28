#include "BoxDial.h"
#include "RemoteMessages.h"
#include "SpotifyDisplay.h"
#include "StopData.h"
#include "LiveState.h"
#include <WiFi.h>
#include <esp_http_client.h>
#include <ctime>

extern "C" esp_err_t esp_crt_bundle_attach(void*);
extern const uint8_t retro[] asm("_binary_media_retro_radio_bin_start");
extern const uint8_t alpine[] asm("_binary_media_col_des_neiges_bin_start");
namespace BoxDial {
namespace {
Preferences* prefs; MatrixPanel_I2S_DMA* panel; BoxThemes::Theme selected;
Retro::Frame frame;
struct Canvas {
  void rect(int x,int y,int w,int h,uint32_t c){panel->fillRect(x,y,w,h,panel->color565(c>>16,(c>>8)&255,c&255));}
};
enum Service { inbox, spotify, line11, corol, sky, total };
struct Result { Service which;bool ok=false; Acacias::Report buses;Acacias::Forecast weather; };
QueueHandle_t queue;bool busy=false;uint32_t next[total]={},drawn=0;unsigned turn=0;
Acacias::Report routes[2];time_t openings[2]={};Acacias::Forecast weather;
bool forecast(Acacias::Forecast& out){
  esp_http_client_config_t cfg={};
  cfg.url="https://api.open-meteo.com/v1/forecast?latitude=48.66763&longitude=6.18834&current=temperature_2m,weather_code&daily=sunrise,sunset&timeformat=unixtime&timezone=Europe%2FParis&forecast_days=2";
  cfg.timeout_ms=5000;cfg.crt_bundle_attach=esp_crt_bundle_attach;
  auto client=esp_http_client_init(&cfg);if(!client)return false;
  char raw[2048];int used=0;
  if(esp_http_client_open(client,0)==ESP_OK && esp_http_client_fetch_headers(client)>=0 && esp_http_client_get_status_code(client)==200){
    while(used<int(sizeof(raw))){int n=esp_http_client_read(client,raw+used,sizeof(raw)-used);if(n<=0)break;used+=n;}
  }
  bool complete=esp_http_client_is_complete_data_received(client);esp_http_client_cleanup(client);
  StaticJsonDocument<1536> doc;
  return complete && used>0 && used<int(sizeof(raw)) && !deserializeJson(doc,raw,used) && Acacias::forecast(doc,out);
}
void worker(void* arg){
  Result r{};r.which=static_cast<Service>(reinterpret_cast<uintptr_t>(arg));
  if(r.which==inbox)RemoteMessages::fetch();
  else if(r.which==spotify)SpotifyDisplay::fetch();
  else if(r.which==sky)r.ok=forecast(r.weather);
  else {char error[96];r.ok=Acacias::fetchDepartures(r.which==line11?bus::Route::Line11:bus::Route::CorolC1,r.buses,error,sizeof(error));}
  xQueueSend(queue,&r,portMAX_DELAY);vTaskDelete(nullptr);
}
}
void begin(Preferences& store,MatrixPanel_I2S_DMA& matrix){
  prefs=&store;panel=&matrix;SpotifyDisplay::begin(store);queue=xQueueCreate(1,sizeof(Result));
  const auto old=store.getUChar("layout0",3),design=store.getUChar("streetDesign",0);
  const unsigned fallback=old==4?BoxThemes::orbite:old==2?(design==3?BoxThemes::alpin:BoxThemes::abribus):BoxThemes::motel;
  const auto n=store.getUChar("boxDial",fallback);
  selected=static_cast<BoxThemes::Theme>(n<BoxThemes::count?n:fallback);
  openings[0]=store.getUInt("open11",0);openings[1]=store.getUInt("openC1",0);
}
BoxThemes::Theme theme(){return selected;}
bool choose(const String& id){
  for(unsigned i=0;i<BoxThemes::count;i++)if(id==BoxThemes::ids[i]){
    if(unsigned(selected)!=i && !prefs->putUChar("boxDial",i))return false;
    selected=static_cast<BoxThemes::Theme>(i);drawn=millis()-125;return true;
  }
  return false;
}
void network(){
  const auto now=millis();const time_t epoch=time(nullptr);Result r{};
  if(queue && xQueueReceive(queue,&r,0)==pdTRUE){
    busy=false;
    if(r.which==inbox)RemoteMessages::finish(now);
    else if(r.which==spotify)SpotifyDisplay::finish(now);
    else if(r.which==sky){if(r.ok)weather=r.weather;next[sky]=now+(r.ok?600000:60000);}
    else{
      const unsigned i=r.which-line11;
      if(r.ok){
        routes[i]=r.buses;auto bus=Acacias::nextDeparture(routes[i],now,epoch);
        const time_t arrival=epoch+bus.seconds;
        if(Acacias::nightBreak(epoch,arrival) && llabs(arrival-openings[i])>Acacias::farSeconds){
          openings[i]=arrival;prefs->putUInt(i?"openC1":"open11",arrival);
        }
        next[r.which]=now+(bus.seconds>=Acacias::farSeconds?240000:bus.seconds>=0 && bus.seconds<90?25000:60000);
      }else next[r.which]=now+60000;
    }
  }
  if(!queue || busy || !WiFi.isConnected() || epoch<1600000000)return;
  for(unsigned n=0;n<total;n++){
    auto s=static_cast<Service>((n+turn)%total);
    if(next[s] && int32_t(now-next[s])<0)continue;
    if(s==inbox && !RemoteMessages::prepare(now))continue;
    if(s==spotify && !SpotifyDisplay::prepare(now))continue;
    turn=(s+1)%total;
    busy=xTaskCreate(worker,"acacias-net",14336,reinterpret_cast<void*>(uintptr_t(s)),1,nullptr)==pdPASS;
    if(!busy){next[s]=now+15000;if(s==inbox)RemoteMessages::noWorker(now);if(s==spotify)SpotifyDisplay::noWorker(now);}
    break;
  }
}
void draw(){
  const auto now=millis();if(now-drawn<125)return;drawn=now;Canvas c;
  if(RemoteMessages::render(frame,now))frame.draw(c);
  else if(WiFi.isConnected() && SpotifyDisplay::playing(now)){
    frame.song(retro,now,true,SpotifyDisplay::title(),SpotifyDisplay::artist(),SpotifyDisplay::trackAge(now),SpotifyDisplay::position(now),SpotifyDisplay::duration());frame.draw(c);
  }else{
    const time_t epoch=time(nullptr);tm local{};const bool known=epoch>1600000000 && localtime_r(&epoch,&local);
    auto stop=Acacias::streetWeather(weather,epoch);
    stop.line11=Acacias::forBoard(Acacias::nextDeparture(routes[0],now,epoch),epoch,openings[0]);
    stop.corol=Acacias::forBoard(Acacias::nextDeparture(routes[1],now,epoch),epoch,openings[1]);
    const NightBus::Scene street{NightBus::data,alpine};
    BoxThemes::paint(c,frame,selected,retro,street,stop,known?local.tm_hour:-1,local.tm_min,local.tm_sec,now);
  }
  panel->flipDMABuffer();
}
}
