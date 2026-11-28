#pragma once
#include "LetterWire.h"
#include <ArduinoJson.h>

namespace Letters {
template<class Text> struct Record {
  uint64_t id=0,until=0,at=0;
  Text owner,subject,body,reply;
  Event state=received;
  bool sent=false;
};
template<class Text> bool visible(const Record<Text>& m,uint64_t now){
  return m.id && now>=1600000000000ULL && now<m.until && m.state==received && m.subject.length();
}
template<class Text> void encodeRecord(const Record<Text>& m,JsonDocument& doc){
  doc["id"]=m.id;doc["until"]=m.until;doc["at"]=m.at;doc["owner"]=m.owner;
  doc["s"]=m.subject;doc["b"]=m.body;doc["r"]=m.reply;doc["e"]=int(m.state);doc["sent"]=m.sent;
}
template<class Text> bool decodeRecord(const JsonDocument& doc,Record<Text>& m){
  const auto id=doc["id"].as<uint64_t>(),until=doc["until"].as<uint64_t>();
  const int state=doc["e"]|0;
  if(id<1600000000000ULL || until<=id || until-id>maxSeconds*1000ULL || state<received || state>replied)return false;
  m.id=id;m.until=until;m.at=doc["at"].as<uint64_t>();m.owner=doc["owner"]|"";
  m.subject=doc["s"]|"";m.body=doc["b"]|"";m.reply=doc["r"]|"";
  m.state=Event(state);m.sent=doc["sent"]|false;return true;
}
}
