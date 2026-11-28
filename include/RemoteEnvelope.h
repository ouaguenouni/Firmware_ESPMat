#pragma once
#include <cstdint>
#include <cstring>
#include <mbedtls/base64.h>
#include <mbedtls/ecdh.h>
#include <mbedtls/gcm.h>
#include <mbedtls/md.h>
#include <mbedtls/platform_util.h>

namespace RemoteEnvelope {
constexpr char domain[] = "ESPMat messages v1";
constexpr size_t maxText = 120;
constexpr unsigned deliveryWindow = 120;
constexpr size_t pointSize = 65;
struct Keys { uint8_t aes[32], topic[16], check[3]; };
struct Message { uint64_t stamp = 0; unsigned seconds = 0; char text[maxText+1] = {}; };
using Random = int (*)(void*, unsigned char*, size_t);

inline bool decode(const char* s, size_t n, uint8_t* bytes, size_t cap, size_t& used) {
  return mbedtls_base64_decode(bytes,cap,&used,reinterpret_cast<const uint8_t*>(s),n)==0;
}
// RFC 5656 uncompressed nistp256 public key in an OpenSSH .pub line.
inline bool sshPoint(const char* line, uint8_t (&point)[pointSize]) {
  constexpr char prefix[]="ecdsa-sha2-nistp256 ";
  constexpr char header[]="\0\0\0\x13" "ecdsa-sha2-nistp256" "\0\0\0\x08" "nistp256" "\0\0\0\x41";
  if (strncmp(line,prefix,sizeof(prefix)-1)) return false;
  const char* blob=line+sizeof(prefix)-1;
  uint8_t raw[sizeof(header)-1+pointSize]; size_t used;
  if (!decode(blob,strcspn(blob," \t\r\n"),raw,sizeof(raw),used) || used!=sizeof(raw) ||
      memcmp(raw,header,sizeof(header)-1) || raw[sizeof(header)-1]!=4) return false;
  memcpy(point,raw+sizeof(header)-1,pointSize);
  return true;
}
// RFC 5869 extract and one expand block. Both public points bind the key to this pairing.
inline bool derive(const uint8_t secret[32], const uint8_t sender[pointSize],
                   const uint8_t radio[pointSize], Keys& out) {
  const auto* sha=mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
  const auto* salt=reinterpret_cast<const uint8_t*>(domain);
  uint8_t prk[32], ids[32], info[pointSize*2+1];
  memcpy(info,sender,pointSize); memcpy(info+pointSize,radio,pointSize); info[sizeof(info)-1]=1;
  const uint8_t label[]="mailbox";
  const bool ok=sha && !mbedtls_md_hmac(sha,salt,sizeof(domain)-1,secret,32,prk) &&
      !mbedtls_md_hmac(sha,prk,32,info,sizeof(info),out.aes) &&
      !mbedtls_md_hmac(sha,out.aes,32,label,sizeof(label)-1,ids);
  if(ok){memcpy(out.topic,ids,sizeof(out.topic));memcpy(out.check,ids+16,sizeof(out.check));}
  mbedtls_platform_zeroize(prk,sizeof(prk));mbedtls_platform_zeroize(ids,sizeof(ids));
  return ok;
}
inline bool exchange(const uint8_t sender[pointSize], uint8_t radio[pointSize], Keys& out, Random random) {
  mbedtls_ecp_group grp; mbedtls_ecp_point peer,local; mbedtls_mpi priv,z;
  mbedtls_ecp_group_init(&grp);mbedtls_ecp_point_init(&peer);mbedtls_ecp_point_init(&local);
  mbedtls_mpi_init(&priv);mbedtls_mpi_init(&z);
  uint8_t secret[32];size_t used=0;
  const bool ok=!mbedtls_ecp_group_load(&grp,MBEDTLS_ECP_DP_SECP256R1) &&
      !mbedtls_ecp_point_read_binary(&grp,&peer,sender,pointSize) && !mbedtls_ecp_check_pubkey(&grp,&peer) &&
      !mbedtls_ecdh_gen_public(&grp,&priv,&local,random,nullptr) &&
      !mbedtls_ecp_point_write_binary(&grp,&local,MBEDTLS_ECP_PF_UNCOMPRESSED,&used,radio,pointSize) && used==pointSize &&
      !mbedtls_ecdh_compute_shared(&grp,&z,&peer,&priv,random,nullptr) &&
      !mbedtls_mpi_write_binary(&z,secret,sizeof(secret)) && derive(secret,sender,radio,out);
  mbedtls_platform_zeroize(secret,sizeof(secret));mbedtls_mpi_free(&priv);mbedtls_mpi_free(&z);
  mbedtls_ecp_point_free(&local);mbedtls_ecp_point_free(&peer);mbedtls_ecp_group_free(&grp);
  return ok;
}
inline bool fresh(uint64_t stamp,uint64_t epochSeconds,uint64_t previous) {
  const auto seconds=stamp/1000;
  return epochSeconds>=1600000000 && stamp>previous &&
         seconds+deliveryWindow>=epochSeconds && seconds<=epochSeconds+10;
}
inline bool open(const char* envelope,size_t length,const uint8_t key[32],uint64_t now,uint64_t last,Message& out) {
  // Base64(nonce[12] || encrypted timestamp[8], duration[2], UTF-8 || GCM tag[16]).
  uint8_t packet[12+10+maxText+16],plain[10+maxText];size_t size=0;
  if(length>4*((sizeof(packet)+2)/3) || !decode(envelope,length,packet,sizeof(packet),size) || size<=38) return false;
  const size_t n=size-28;
  mbedtls_gcm_context gcm; mbedtls_gcm_init(&gcm);
  const bool authenticated=!mbedtls_gcm_setkey(&gcm,MBEDTLS_CIPHER_ID_AES,key,256) &&
      !mbedtls_gcm_auth_decrypt(&gcm,n,packet,12,reinterpret_cast<const uint8_t*>(domain),sizeof(domain)-1,
                                packet+size-16,16,packet+12,plain);
  mbedtls_gcm_free(&gcm);
  if(!authenticated)return false;
  uint64_t stamp=0;for(unsigned i=0;i<8;i++)stamp=(stamp<<8)|plain[i];
  const unsigned seconds=(unsigned(plain[8])<<8)|plain[9];
  if(!fresh(stamp,now,last) || seconds<5 || seconds>120)return false;
  bool visible=false;
  for(size_t i=10;i<n;i++){if(plain[i]<32 || plain[i]==127)return false;visible|=plain[i]!=' ';}
  if(!visible)return false;
  out.stamp=stamp;out.seconds=seconds;memcpy(out.text,plain+10,n-10);out.text[n-10]=0;
  return true;
}
}
