#pragma once
#include "RemoteEnvelope.h"
#include <algorithm>

namespace Letters {
constexpr unsigned maxSeconds=3600, maxSubject=120, maxBody=896, maxReply=160;
constexpr size_t maxPlain=11+maxSubject+maxBody, maxWire=3+4*((28+maxPlain+2)/3);
constexpr char inbound[]="Acacias letter v3", outbound[]="Acacias receipt v3";
enum Event : uint8_t { received=1, read=2, replied=3 };
struct Letter {
  uint64_t id=0, until=0;
  char subject[maxSubject+1]={}, body[maxBody+1]={};
};
inline uint64_t unpack64(const uint8_t* p){
  uint64_t v=0;for(unsigned i=0;i<8;i++)v=(v<<8)|p[i];return v;
}
inline void pack64(uint8_t* p,uint64_t v){
  for(int i=7;i>=0;i--){p[i]=uint8_t(v);v>>=8;}
}
inline bool validText(const uint8_t* p,size_t n,bool multiline=false){
  for(size_t i=0;i<n;i++){
    if((p[i]<32 && !(multiline && p[i]=='\n')) || p[i]==127)return false;
    if(p[i]<128)continue;
    unsigned count=p[i]>=0xf0?3:p[i]>=0xe0?2:1;
    if(p[i]<0xc2 || p[i]>0xf4 || i+count>=n)return false;
    if((p[i]==0xe0 && p[i+1]<0xa0)||(p[i]==0xed && p[i+1]>=0xa0)||
       (p[i]==0xf0 && p[i+1]<0x90)||(p[i]==0xf4 && p[i+1]>=0x90))return false;
    while(count--)if((p[++i]&0xc0)!=0x80)return false;
  }
  return true;
}
inline bool open(const char* wire,size_t length,const uint8_t* key,uint64_t now,Letter& letter){
  if(length<4 || length>maxWire || memcmp(wire,"M3.",3))return false;
  uint8_t packet[28+maxPlain];size_t used=0;
  if(!RemoteEnvelope::decode(wire+3,length-3,packet,sizeof(packet),used)||used<40)return false;
  const size_t n=used-28;uint8_t plain[maxPlain];
  mbedtls_gcm_context g;mbedtls_gcm_init(&g);
  bool ok=!mbedtls_gcm_setkey(&g,MBEDTLS_CIPHER_ID_AES,key,256) &&
    !mbedtls_gcm_auth_decrypt(&g,n,packet,12,(const uint8_t*)inbound,sizeof(inbound)-1,packet+used-16,16,packet+12,plain);
  mbedtls_gcm_free(&g);if(!ok)return false;
  const uint64_t id=unpack64(plain);const unsigned ttl=plain[8]*256+plain[9],title=plain[10];
  if(now<1600000000000ULL || id<1600000000000ULL || id>now+10000 || ttl<5 || ttl>maxSeconds ||
     now>=id+ttl*1000ULL || !title || title>maxSubject || n<11+title || n-11-title>maxBody)return false;
  if(!validText(plain+11,title) || !validText(plain+11+title,n-11-title,true))return false;
  letter.id=id;letter.until=id+ttl*1000ULL;
  memcpy(letter.subject,plain+11,title);letter.subject[title]=0;
  memcpy(letter.body,plain+11+title,n-11-title);letter.body[n-11-title]=0;
  return strspn(letter.subject," ")!=title;
}
constexpr unsigned queryLimit=12;
struct Query { uint64_t stamp=0, ids[queryLimit]={};unsigned count=0; };
inline bool openQuery(const char* wire,size_t length,const uint8_t* key,uint64_t now,Query& result){
  constexpr char label[]="Acacias query v3";
  if(length<4 || length>192 || memcmp(wire,"Q3.",3))return false;
  uint8_t packet[28+8+8*queryLimit],plain[8+8*queryLimit];size_t used=0;
  if(!RemoteEnvelope::decode(wire+3,length-3,packet,sizeof(packet),used) || used<44 || (used-36)%8)return false;
  const size_t n=used-28;
  mbedtls_gcm_context g;mbedtls_gcm_init(&g);
  bool ok=!mbedtls_gcm_setkey(&g,MBEDTLS_CIPHER_ID_AES,key,256) &&
    !mbedtls_gcm_auth_decrypt(&g,n,packet,12,(const uint8_t*)label,sizeof(label)-1,packet+used-16,16,packet+12,plain);
  mbedtls_gcm_free(&g);if(!ok)return false;
  const auto stamp=unpack64(plain);
  if(stamp>now+10000 || now>stamp+120000 || result.stamp>=stamp)return false;
  result.stamp=stamp;result.count=(n-8)/8;
  for(unsigned i=0;i<result.count;i++)result.ids[i]=unpack64(plain+8+i*8);
  return true;
}
inline bool receipt(const uint8_t* key,uint64_t id,Event event,uint64_t at,const char* reply,
                    char* wire,size_t capacity,RemoteEnvelope::Random random){
  const size_t n=strlen(reply);
  if(event<received || event>replied || n>maxReply || (event==replied)!=(n>0) || !validText((const uint8_t*)reply,n))return false;
  uint8_t plain[17+maxReply], packet[28+sizeof(plain)];size_t encoded=0;
  pack64(plain,id);plain[8]=event;pack64(plain+9,at);memcpy(plain+17,reply,n);
  mbedtls_gcm_context g;mbedtls_gcm_init(&g);
  bool ok=!random(nullptr,packet,12) && !mbedtls_gcm_setkey(&g,MBEDTLS_CIPHER_ID_AES,key,256) &&
    !mbedtls_gcm_crypt_and_tag(&g,MBEDTLS_GCM_ENCRYPT,17+n,packet,12,(const uint8_t*)outbound,sizeof(outbound)-1,
                              plain,packet+12,16,packet+29+n);
  mbedtls_gcm_free(&g);
  if(!ok || capacity<5 || mbedtls_base64_encode((uint8_t*)wire+3,capacity-3,&encoded,packet,45+n) || encoded+3>=capacity)return false;
  memcpy(wire,"R3.",3);wire[encoded+3]=0;return true;
}
inline bool returnTopics(const uint8_t* key,uint8_t (&topics)[32]){
  constexpr char label[]="Acacias return topics v3";
  return !mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256),key,32,
                          (const uint8_t*)label,sizeof(label)-1,topics);
}
}
