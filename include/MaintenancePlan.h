#pragma once
#include "FirmwareVersion.h"
#include "UpdateVersion.h"
#include <cstring>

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
}
