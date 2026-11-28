#include "StopData.h"
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <memory>
#include "stan_ca.h"

namespace Acacias {
const char* const rootCA=STAN_ROOT_CA;
class StanBody : public Stream {
public:
  stan::Parser parser;
  size_t write(uint8_t c) override { return parser.feed(c) ? 1 : 0; }
  size_t write(const uint8_t* data, size_t length) override {
    size_t i=0;
    while (i<length && parser.feed(data[i])) ++i;
    return i;
  }
  int available() override { return 0; }
  int read() override { return -1; }
  int peek() override { return -1; }
  void flush() override {}
};

bool fetchDepartures(bus::Route route, Report& out, char* error, size_t capacity) {
  WiFiClientSecure client;
  client.setCACert(STAN_ROOT_CA);
  client.setHandshakeTimeout(10);
  HTTPClient http;
  http.setConnectTimeout(6500);
  http.setTimeout(8500);
  http.setReuse(false);
  if (!http.begin(client, "https://www.reseau-stan.com/?type=476")) {
    snprintf(error, capacity, "Connexion Stan indisponible.");
    return false;
  }
  const char* headers[]={"Date"};
  http.collectHeaders(headers,1);
  http.addHeader("Content-Type","application/x-www-form-urlencoded");
  http.addHeader("X-Requested-With","XMLHttpRequest");
  const String query = String("requete=tempsreel_submit&requete_val%5Barret%5D=stop_point%3AGST%3ASP%3ASP%3A") + bus::stopFor(route).code;
  const int status = http.POST(query);
  if (status != 200) { snprintf(error,capacity,"Stan HTTP %d",status); return false; }
  out.sampleMs=millis();
  out.sampleEpoch=time(nullptr);
  // HTTP Date is stamped when Stan builds the report. Align across a minute boundary
  // if TLS or transport took a second. Keep the clock as fallback for a missing Date.
  const String date=http.header("Date");
  int hour=0,minute=0,second=0;
  if(date.length()==29 && sscanf(date.c_str()+17,"%2d:%2d:%2d GMT",&hour,&minute,&second)==3 &&
      hour<24 && minute<60 && second<60) {
    const int lag=(int(out.sampleEpoch%86400)-hour*3600-minute*60-second+86400)%86400;
    if(lag<=30){out.sampleEpoch-=lag;out.sampleMs-=1000U*lag;}
  }
  const int length = http.getSize();
  std::unique_ptr<StanBody> body(new(std::nothrow) StanBody);
  if (body && length<=int(stan::MAX_BODY)) {
    const int bytes = http.writeToStream(body.get());
    if (bytes>0 && size_t(bytes)==body->parser.bytes() && (length<0 || bytes==length) && body->parser.finish()) {
      out.buses = bus::departuresFor(body->parser, route);
      return true;
    }
  }
  snprintf(error,capacity,"Reponse Stan indisponible ou incomplete.");
  return false;
}
}
