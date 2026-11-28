#pragma once
#include <stdint.h>

namespace PhoneAudioRelay {
enum class Action { None, Connect, StartLine };

// The main loop owns this state. A manual stop lasts until the next boot or
// explicit resume. Unexpected speaker loss keeps automatic reconnect armed.
struct State {
  bool enabled = false, paused = false;
  uint32_t lastConnect = 0, lastLine = 0;
  static constexpr uint32_t connectInterval = 15000, lineInterval = 5000;

  void configure(bool on, uint32_t now, uint32_t startupDelay = 0) {
    enabled = on;
    paused = false;
    lastConnect = now - connectInterval + startupDelay;
    lastLine = now - lineInterval;
  }
  void pause() { paused = enabled; }
  Action next(uint32_t now, bool connected, bool busy) {
    if (!enabled || paused || busy) return Action::None;
    uint32_t& last = connected ? lastLine : lastConnect;
    if (now - last < (connected ? lineInterval : connectInterval)) return Action::None;
    last = now;
    return connected ? Action::StartLine : Action::Connect;
  }
};
}
