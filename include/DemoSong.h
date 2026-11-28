#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace DemoSong {
// The bundled WAV is canonical 8-bit mono PCM at 11.025 kHz. The same bytes are
// served to the browser and read directly from flash by the Bluetooth callback.
constexpr uint32_t rate = 11025, outputRate = 4 * rate;
class Clip {
  const uint8_t* pcm = nullptr;
  uint32_t length = 0;
  static uint32_t little32(const uint8_t* p) {
    return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
  }
  int sample(uint32_t i) const { return (int(pcm[i]) - 128) * 256; }
public:
  Clip(const uint8_t* wav, size_t size) {
    if (size < 44 || memcmp(wav, "RIFF", 4) || memcmp(wav + 8, "WAVEfmt ", 8) ||
        little32(wav + 16) != 16 || little32(wav + 20) != 0x00010001 ||
        little32(wav + 24) != rate || little32(wav + 32) != 0x00080001 ||
        memcmp(wav + 36, "data", 4)) return;
    const uint32_t frames = little32(wav + 40);
    if (!frames || frames > size - 44 || frames > UINT32_MAX / 1000) return;
    pcm = wav + 44; length = frames;
  }
  uint32_t durationMs() const { return length * 1000 / rate; }
  uint32_t outputFrames() const { return length * 4; }

  int16_t output(uint32_t frame) const {
    const uint32_t index = frame / 4;
    if (index >= length) return 0;
    const int a = sample(index), b = index + 1 < length ? sample(index + 1) : 0;
    return int16_t(a + (b-a) * int(frame % 4) / 4);
  }

  // Match the four-sample average used by the A2DP FFT capture. Seek by the
  // board clock for browser playback, even when an HTTP request delayed a frame.
  void windowAt(uint32_t ms, int16_t* dest, size_t count) const {
    const int32_t end = int32_t(uint64_t(ms) * rate / 1000);
    for (size_t i = 0; i < count; ++i) {
      const int32_t index = end - int32_t(count) + int32_t(i);
      if (index < 0 || uint32_t(index) >= length) { dest[i] = 0; continue; }
      const int a = sample(index), b = uint32_t(index + 1) < length ? sample(index + 1) : 0;
      dest[i] = int16_t((5*a + 3*b) / 8);
    }
  }
};
}
