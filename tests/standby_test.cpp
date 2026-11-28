#include "FirmwareVersion.h"
#include "MaintenancePlan.h"
#include "StandbyCard.h"
#include <ArduinoJson.h>
#include <array>
#include <cassert>
#include <cstring>
#include <fstream>

using Frame = std::array<uint8_t, 64 * 32>;

static Frame render(Standby::Stage stage, unsigned percent=0, const char* code="") {
  Frame frame;
  frame.fill(255);
  Standby::render([&](int x, int y, unsigned ink) {
    assert(x >= 0 && x < 64 && y >= 0 && y < 32);
    assert(ink < sizeof(Standby::palette)/sizeof(Standby::palette[0]));
    frame[64*y+x] = ink;
  }, stage, percent, code);
  for (auto ink : frame) assert(ink != 255);
  return frame;
}

static void testCard() {
  using Standby::Stage;
  const Frame card = render(Stage::card);
  for (int i=0; i<64*32; ++i) {
    const unsigned pair = Standby::cardPixels[i/2];
    assert(card[i] == (i%2 ? pair & 15 : pair >> 4));
  }
  for (auto stage : {Stage::code, Stage::wifi, Stage::check, Stage::download, Stage::verify, Stage::done, Stage::retry}) {
    const Frame status = render(stage, 46, "012345");
    assert(status != card);
    for (int y=0; y<32; ++y)
      for (int x=0; x<64; ++x)
        if (y<21 || y>29 || x<15 || x>48) assert(status[64*y+x] == card[64*y+x]);
  }
  for (unsigned percent=0; percent<=100; ++percent) {
    const auto frame = render(Stage::download, percent);
    assert(frame == render(Stage::prepare, percent));
    for (unsigned x=0; x<30; ++x)
      assert(frame[64*28+17+x] == (x<30*percent/100 ? 6 : 1));
  }
  assert(render(Stage::download, 101) == render(Stage::download, 100));
  char pin[] = "000000";
  const Frame zero = render(Stage::code, 0, pin);
  for (int digit=0; digit<6; ++digit) {
    pin[digit] = '8';
    assert(render(Stage::code, 0, pin) != zero);
    pin[digit] = '0';
  }
}

static void testMigration() {
  using namespace MaintenancePlan;
  assert(completedRadio(ESPMAT_VERSION, true, ESPMAT_VERSION));
  assert(!completedRadio(ESPMAT_VERSION, false, ESPMAT_VERSION));
  assert(!completedRadio("1.3.1", true, ESPMAT_VERSION));
  assert(newer("1.4.0","1.3.1") && !newer("1.4.0","1.4.0") && !newer("latest","1.4.0"));
  assert(matchesSuffix("bytes 10000-1302575/1302576",10000,1302576));
  assert(matchesSuffix("bytes 63-63/64",63,64));
  assert(!matchesSuffix(nullptr,32,64));
  assert(!matchesSuffix("bytes 0-63/64",0,64));
  assert(!matchesSuffix("bytes 0-63/64",32,64));
  assert(!matchesSuffix("bytes 32-62/64",32,64));
  assert(!matchesSuffix("bytes 32-63/65",32,64));
  assert(!matchesSuffix("bytes 32-63/*",32,64));
  assert(!matchesSuffix("bytes 64-63/64",64,64));
  assert(!prepareOnBoot(false,false,false,false)); // Ordinary radio boot
  assert(prepareOnBoot(true,false,false,false));   // First boot after legacy OTA, including a power cut
  assert(!prepareOnBoot(true,false,true,false));   // Network failure returns to the radio
  assert(!prepareOnBoot(true,false,false,true));   // Already verified on an earlier boot
  assert(prepareOnBoot(false,true,true,false));    // Local retry after a failure
  assert(prepareOnBoot(false,true,false,true));    // Resume between verification and switching slots
  for (bool preparing : {false,true}) {
    const auto running = preparing ? radioAddress : recoveryAddress;
    const auto target = preparing ? recoveryAddress : radioAddress;
    const auto size = preparing ? recoverySize : radioSize;
    assert(validSlots(preparing,running,running,target,size));
    assert(!validSlots(preparing,running,target,target,size));
    assert(!validSlots(preparing,running,running,running,size));
    assert(!validSlots(preparing,running,running,target,size-1));
    assert(!validSlots(preparing,target,target,running,size));
  }
}

// The installed v1.3.x recovery parses a mutable 768-byte buffer with ArduinoJson 6.
static void testManifest(const char* path) {
  char bytes[768];
  std::ifstream input(path, std::ios::binary);
  assert(input.is_open());
  input.read(bytes,sizeof(bytes));
  const auto count = input.gcount();
  assert(count>0 && count<static_cast<int>(sizeof(bytes)));
  StaticJsonDocument<768> manifest;
  assert(!deserializeJson(manifest,bytes,count));
  assert(manifest["schema"]==1 && manifest["target"]==ESPMAT_TARGET && manifest["version"]==ESPMAT_VERSION);
  assert(manifest["asset"]=="firmware.bin" && manifest["updater_asset"]=="updater.bin");
  assert(manifest["updater_id"]==MaintenancePlan::recoveryID);
  assert(manifest["size"].as<unsigned>()>288 && manifest["size"].as<unsigned>()<=MaintenancePlan::radioSize);
  assert(manifest["updater_size"].as<unsigned>()>288 && manifest["updater_size"].as<unsigned>()<=MaintenancePlan::recoverySize);
  assert(strlen(manifest["sha256"] | "")==64 && strlen(manifest["updater_sha256"] | "")==64);
}

int main(int argc, char** argv) {
  testCard();
  testMigration();
  if (argc==2) testManifest(argv[1]);
}
