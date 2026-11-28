#pragma once
#include "RemoteEnvelope.h"
#include <cstdio>

namespace MessagePairing {
using namespace RemoteEnvelope;
constexpr unsigned capacity = 4;
constexpr uint32_t lifetime = 180000;
constexpr char storageKey[] = "msgPeers2", legacyKey[] = "msgPeer1";

struct Peer {
  uint8_t sender[pointSize], receiver[pointSize];
  Keys keys;
  uint64_t last;
};
struct Registry {
  Peer peers[capacity];
  unsigned count() const {
    unsigned n=0;
    for (const auto& peer : peers) if (peer.sender[0]) ++n;
    return n;
  }
  int indexFor(const uint8_t* sender) const {
    int empty=-1;
    for (unsigned i=0;i<capacity;++i) {
      if (!memcmp(peers[i].sender,sender,pointSize)) return i;
      if (!peers[i].sender[0] && empty<0) empty=i;
    }
    return empty;
  }
};
template<class Storage> void load(Storage& storage, Registry& out) {
  // The former single-sender key is never loaded, even if cleanup is interrupted.
  if (storage.isKey(legacyKey)) storage.remove(legacyKey);
  if (!storage.isKey(storageKey) || storage.getBytesLength(storageKey)!=sizeof(out) ||
      storage.getBytes(storageKey,&out,sizeof(out))!=sizeof(out)) out={};
}

// Addresses are packed in network order. Use the socket endpoints, never proxy headers.
inline bool onLan(uint32_t station,uint32_t mask,uint32_t local,uint32_t remote,uint32_t gateway) {
  const uint32_t network=station & mask;
  return station && mask && local==station && remote && remote!=station && remote!=gateway &&
         (remote>>28)<14 && (remote>>24)!=127 && (remote & mask)==network &&
         remote!=network && remote!=(network | ~mask);
}
inline void hex(const uint8_t* bytes,size_t n,char* out) {
  constexpr char alphabet[]="0123456789abcdef";
  for (size_t i=0;i<n;++i) {out[2*i]=alphabet[bytes[i]>>4];out[2*i+1]=alphabet[bytes[i]&15];}
  out[2*n]=0;
}
inline bool equal(const char* expected, const char* supplied,size_t n) {
  if (strlen(supplied)!=n) return false;
  unsigned diff=0;
  for (size_t i=0;i<n;++i) diff|=expected[i]^supplied[i];
  return diff==0;
}
inline bool tag(const Keys& keys,const char* token,const char* pin,char (&out)[65]) {
  char message[80];
  int n=pin ? snprintf(message,sizeof(message),"ESPMat confirm v2 %s %s",token,pin)
            : snprintf(message,sizeof(message),"ESPMat accepted v2 %s",token);
  const auto* sha=mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
  uint8_t digest[32];
  if (n<0 || size_t(n)>=sizeof(message) || !sha ||
      mbedtls_md_hmac(sha,keys.aes,sizeof(keys.aes),reinterpret_cast<uint8_t*>(message),n,digest)) return false;
  hex(digest,sizeof(digest),out);
  mbedtls_platform_zeroize(digest,sizeof(digest));
  return true;
}
enum class Stage { idle, invited, adding, removing, accepted };
struct Session {
  Stage stage=Stage::idle;
  uint32_t owner=0, station=0, since=0;
  char token[33]={};
  bool live(uint32_t now) const { return stage!=Stage::idle && now-since<lifetime; }
  bool matches(uint32_t client,uint32_t local,uint32_t now,const char* supplied) const {
    return live(now) && client==owner && local==station && equal(token,supplied,32);
  }
};
}
