#include "SpotifyDisplay.h"
#include "SpotifyPlayback.h"
#include "Display.h"
#include <esp_http_client.h>
#include <esp_system.h>
#include <mbedtls/sha256.h>
#include <algorithm>
#include <cstdlib>

extern "C" esp_err_t esp_crt_bundle_attach(void*);
namespace SpotifyDisplay {
namespace {
constexpr char callback[]="http://127.0.0.1:43819/callback";
constexpr char scope[]="user-read-currently-playing";
constexpr uint32_t pollMs=8000;
enum class Op { Exchange, Refresh, Player };
Preferences* prefs=nullptr;
String client,refresh,access,challengeState,verifier,pairClient,authCode;
String song,artists,trackId;
std::string songPixels,artistPixels;
uint32_t generation=0,issuedAt=0,nextAt=0,expiresAt=0,sampledAt=0,trackAt=0,progress=0,lengthMs=0;
bool active=false,scheduled=false;
const char* message="Compte Spotify à associer.";
struct Work { Op op=Op::Player;uint32_t generation=0;String client,secret,code; } work;
struct Reply {
  int http=0;unsigned retry=0,expires=0;bool parsed=false,playing=false,invalidGrant=false;
  String access,refresh,title,artists,id;uint32_t progress=0,duration=0;
} result;

String base64url(const uint8_t* bytes,size_t n){
  static const char abc[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
  String s;s.reserve((n*4+2)/3);uint32_t bits=0;unsigned count=0;
  for(size_t i=0;i<n;i++){bits=(bits<<8)|bytes[i];count+=8;while(count>=6){count-=6;s+=abc[(bits>>count)&63];}}
  if(count)s+=abc[(bits<<(6-count))&63];return s;
}
String randomKey(){uint8_t bytes[32];esp_fill_random(bytes,sizeof(bytes));return base64url(bytes,sizeof(bytes));}
String encode(const String& input){
  String s;s.reserve(input.length()+16);const char hex[]="0123456789ABCDEF";
  for(size_t i=0;i<input.length();i++){
    const uint8_t c=input[i];if(isalnum(c)||c=='-'||c=='.'||c=='_'||c=='~')s+=char(c);
    else{s+='%';s+=hex[c>>4];s+=hex[c&15];}
  }return s;
}
void clearSong(){active=false;song="";artists="";trackId="";songPixels.clear();artistPixels.clear();progress=lengthMs=0;}
void limitText(String& s,unsigned n){
  if(s.length()<=n)return;
  while(n && (uint8_t(s[n])&0xc0)==0x80)--n;
  s.remove(n);
}
void after(uint32_t now,uint32_t delay){nextAt=now+delay;scheduled=true;}
bool validClient(const String& id){if(id.length()!=32)return false;for(unsigned i=0;i<32;i++)if(!isxdigit(id[i]))return false;return true;}
esp_err_t header(esp_http_client_event_t* e){
  if(e->event_id==HTTP_EVENT_ON_HEADER && !strcasecmp(e->header_key,"Retry-After"))
    result.retry=std::min(172800ul,strtoul(e->header_value,nullptr,10));
  return ESP_OK;
}
class ResponseReader {
  esp_http_client_handle_t http;char bytes[384];unsigned pos=0,used=0,total=0;
public:
  explicit ResponseReader(esp_http_client_handle_t h):http(h){}
  int read(){
    if(pos==used){
      if(total>=40000)return -1;
      int n=esp_http_client_read(http,bytes,sizeof(bytes));if(n<=0)return -1;
      total+=n;used=n;pos=0;
    }return uint8_t(bytes[pos++]);
  }
  size_t readBytes(char* dst,size_t n){size_t i=0;for(;i<n;i++){int v=read();if(v<0)break;dst[i]=char(v);}return i;}
};
void readResult(esp_http_client_handle_t http,bool player){
  if(result.http==204){result.parsed=true;return;}
  if(result.http!=200 && result.http!=400)return;
  StaticJsonDocument<384> filter;
  if(player){
    filter["is_playing"]=true;filter["currently_playing_type"]=true;filter["progress_ms"]=true;
    auto item=filter.createNestedObject("item");item["name"]=true;item["id"]=true;item["type"]=true;item["duration_ms"]=true;
    item["artists"][0]["name"]=true;
  }else{for(const char* k:{"access_token","refresh_token","expires_in","error","scope"})filter[k]=true;}
  DynamicJsonDocument doc(player?4096:3072);ResponseReader body(http);
  if(deserializeJson(doc,body,DeserializationOption::Filter(filter)))return;
  if(result.http==400){result.invalidGrant=!strcmp(doc["error"]|"","invalid_grant");return;}
  if(!player){
    result.access=doc["access_token"]|"";result.refresh=doc["refresh_token"]|"";
    result.expires=doc["expires_in"]|3600;
    result.parsed=result.access.length()>0 && result.access.length()<=2048 && result.refresh.length()<=2048;
    return;
  }
  const auto kind=SpotifyPlayback::classify(result.http,doc.as<JsonVariantConst>());
  result.parsed=kind!=SpotifyPlayback::Kind::Invalid;
  if(kind!=SpotifyPlayback::Kind::Track)return;
  result.title=doc["item"]["name"]|"";limitText(result.title,190);
  result.id=doc["item"]["id"]|"";
  for(JsonObjectConst artist:doc["item"]["artists"].as<JsonArrayConst>()){
    const char* name=artist["name"]|"";
    if(*name){if(result.artists.length())result.artists+=", ";result.artists+=name;}
    if(result.artists.length()>185){limitText(result.artists,190);break;}
  }
  result.playing=true;result.duration=doc["item"]["duration_ms"]|0u;result.progress=doc["progress_ms"]|0u;
}
}
void begin(Preferences& p){
  prefs=&p;String saved=p.getString("spDisplay","");
  if(saved.length()>32 && validClient(saved.substring(0,32))){
    client=saved.substring(0,32);refresh=saved.substring(32);message="En attente de Spotify.";
  }
}
String authorize(const String& id){
  if(!validClient(id))return {};
  challengeState=randomKey();verifier=randomKey();pairClient=id;issuedAt=millis();authCode="";
  uint8_t hash[32];
  if(mbedtls_sha256_ret(reinterpret_cast<const uint8_t*>(verifier.c_str()),verifier.length(),hash,0)!=0){
    challengeState="";verifier="";return {};
  }
  return String("https://accounts.spotify.com/authorize?response_type=code&client_id=")+id+
    "&scope="+scope+"&redirect_uri="+encode(callback)+"&state="+challengeState+
    "&code_challenge_method=S256&code_challenge="+base64url(hash,sizeof(hash));
}
bool complete(const String& state,const String& code){
  if(challengeState.isEmpty() || state!=challengeState || uint32_t(millis()-issuedAt)>600000 ||
     code.isEmpty() || code.length()>1024)return false;
  challengeState="";authCode=code;scheduled=false;message="Association en cours…";return true;
}
bool forget(){
  if(prefs->isKey("spDisplay") && !prefs->remove("spDisplay"))return false;
  generation++;client="";refresh="";access="";challengeState="";authCode="";pairClient="";verifier="";
  scheduled=false;clearSong();message="Compte Spotify à associer.";return true;
}
bool prepare(uint32_t now){
  if(scheduled && int32_t(now-nextAt)<0)return false;
  if(!authCode.length() && !refresh.length())return false;
  work={};work.generation=generation;
  if(authCode.length()){work.op=Op::Exchange;work.client=pairClient;work.secret=verifier;work.code=authCode;}
  else if(!access.length()||int32_t(now-expiresAt)>=0){work.op=Op::Refresh;work.client=client;work.secret=refresh;}
  else{work.op=Op::Player;work.secret=access;}
  return true;
}
void fetch(){
  result={};const bool player=work.op==Op::Player;
  esp_http_client_config_t cfg={};
  cfg.url=player?"https://api.spotify.com/v1/me/player/currently-playing":"https://accounts.spotify.com/api/token";
  cfg.method=player?HTTP_METHOD_GET:HTTP_METHOD_POST;cfg.crt_bundle_attach=esp_crt_bundle_attach;
  cfg.disable_auto_redirect=true;cfg.timeout_ms=6500;cfg.event_handler=header;cfg.buffer_size_tx=3072;
  esp_http_client_handle_t http=esp_http_client_init(&cfg);if(!http)return;
  String post,authorization;
  if(player){authorization="Bearer "+work.secret;esp_http_client_set_header(http,"Authorization",authorization.c_str());}
  else{
    esp_http_client_set_header(http,"Content-Type","application/x-www-form-urlencoded");
    post="client_id="+work.client;
    if(work.op==Op::Refresh)post+="&grant_type=refresh_token&refresh_token="+encode(work.secret);
    else post+="&grant_type=authorization_code&redirect_uri="+encode(callback)+"&code_verifier="+encode(work.secret)+"&code="+encode(work.code);
  }
  if(esp_http_client_open(http,post.length())==ESP_OK &&
     (post.isEmpty()||esp_http_client_write(http,post.c_str(),post.length())==int(post.length()))){
    esp_http_client_fetch_headers(http);result.http=esp_http_client_get_status_code(http);readResult(http,player);
  }
  esp_http_client_cleanup(http);
}
void finish(uint32_t now){
  const auto op=work.op;
  const bool current=work.generation==generation && (op!=Op::Exchange || (!authCode.isEmpty() && authCode==work.code));
  work={};
  if(!current){result={};return;}
  if(result.http==429){after(now,std::max(1u,result.retry?result.retry:30u)*1000);message="Spotify demande de patienter.";}
  else if(op==Op::Player && result.http==401){access="";clearSong();after(now,1000);message="Renouvellement de l’accès Spotify.";}
  else if(op==Op::Refresh && result.invalidGrant){forget();message="Autorisation expirée. Associe à nouveau ton compte.";}
  else if(result.parsed && (result.http==200 || result.http==204) && op==Op::Player){
    if(result.playing){
      if(!active || song!=result.title || artists!=result.artists || trackId!=result.id){
        trackAt=now;song=result.title;artists=result.artists;trackId=result.id;
        songPixels=Display::label(song.c_str());artistPixels=Display::label(artists.c_str());
      }
      active=true;progress=result.progress;lengthMs=result.duration;sampledAt=now;message="Lecture en cours.";
    }else{clearSong();message="En attente d’un morceau.";}
    after(now,pollMs);
  }else if(result.http==200 && result.parsed && op!=Op::Player){
    const String id=op==Op::Exchange?pairClient:client;
    const String token=result.refresh.length()?result.refresh:(op==Op::Refresh?refresh:String());
    if(token.isEmpty() || ((token!=refresh || client!=id) && !prefs->putString("spDisplay",id+token))){
      message="Impossible de mémoriser le compte. Recommence l’association.";after(now,30000);
    }else{
      if(op==Op::Exchange)clearSong();
      client=id;refresh=token;access=result.access;
      expiresAt=now+(std::min(7200u,std::max(61u,result.expires))-60)*1000;
      scheduled=false;message="Compte associé. Recherche du morceau…";
    }
    if(op==Op::Exchange){authCode="";verifier="";pairClient="";}
  }else{
    if(op==Op::Exchange && result.http>=400 && result.http<500){authCode="";verifier="";pairClient="";}
    if(result.http==403){clearSong();message="Accès refusé par Spotify. Vérifie le compte autorisé dans ton application.";}
    else message=op==Op::Exchange?"Association inachevée. Vérifie le retour Spotify.":"Spotify indisponible. Nouvel essai automatique.";
    after(now,30000);
  }
  result={};
}
void noWorker(uint32_t now){work={};after(now,10000);message="Mémoire occupée. Nouvel essai automatique.";}
bool playing(uint32_t now){return SpotifyPlayback::fresh(active,now,sampledAt,progress,lengthMs);}
const std::string& title(){return songPixels;}
const std::string& artist(){return artistPixels;}
uint32_t trackAge(uint32_t now){return now-trackAt;}
uint32_t position(uint32_t now){uint32_t v=progress+(now-sampledAt);return lengthMs?std::min(lengthMs,v):v;}
uint32_t duration(){return lengthMs;}
void status(JsonObject out,uint32_t now){
  out["linked"]=refresh.length()>0;out["message"]=message;out["playing"]=playing(now);
  if(playing(now)){out["title"]=song;out["artist"]=artists;out["track"]=trackId;}
}
}
