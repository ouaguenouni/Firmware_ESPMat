#pragma once
#include "FirmwareVersion.h"
#include "UpdateVersion.h"
#include <cstring>
#include <cstdio>

namespace MaintenancePlan {
constexpr char recoveryID[]=ESPMAT_RECOVERY_ID;
constexpr uint32_t radioAddress=0x10000, radioSize=0x2b0000, recoveryAddress=0x2c0000, recoverySize=0x130000;
inline bool newer(const char* requested,const char* installed){
  uint32_t target,here;
  return parseUpdateVersion(requested,target) && parseUpdateVersion(installed,here) && target>here;
}
inline bool completedRadio(const char* target,bool dirty,const char* installed){
  return dirty && !strcmp(target,installed);
}
inline bool prepareOnBoot(bool completed,bool requested,bool previousFailure,bool ready){
  return requested || (completed && !previousFailure && !ready);
}
inline bool validSlots(bool preparing,uint32_t running,uint32_t boot,uint32_t destination,uint32_t capacity){
  return running==boot && (preparing
    ? running==radioAddress && destination==recoveryAddress && capacity==recoverySize
    : running==recoveryAddress && destination==radioAddress && capacity==radioSize);
}

// Only append a partial response for exactly the missing suffix of this image.
inline bool matchesSuffix(const char* contentRange, unsigned offset, unsigned size) {
  if (!offset || offset >= size || !contentRange) return false;
  char expected[48];
  std::snprintf(expected, sizeof(expected), "bytes %u-%u/%u", offset, size - 1, size);
  return std::strcmp(contentRange, expected) == 0;
}
}
