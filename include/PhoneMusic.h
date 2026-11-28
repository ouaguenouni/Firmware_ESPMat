#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>

// Independent mono IMA ADPCM blocks. Each starts with a signed little-endian
// predictor and a step index, followed by low-nibble-first differences.
namespace PhoneMusic {
constexpr unsigned rate = 22050, blockBytes = 128, blockSamples = 249;
constexpr int steps[] = {7,8,9,10,11,12,13,14,16,17,19,21,23,25,28,31,
  34,37,41,45,50,55,60,66,73,80,88,97,107,118,130,143,157,173,190,209,
  230,253,279,307,337,371,408,449,494,544,598,658,724,796,876,963,1060,
  1166,1282,1411,1552,1707,1878,2066,2272,2499,2749,3024,3327,3660,4026,
  4428,4871,5358,5894,6484,7132,7845,8630,9493,10442,11487,12635,13899,
  15289,16818,18500,20350,22385,24623,27086,29794,32767};

class Stream {
  // Classic ESP32 instruction RAM permits only aligned 32-bit accesses.
  // Volatile also prevents the compiler from narrowing reads to byte loads.
  volatile uint32_t* words = nullptr;
  unsigned capacity = 0, inBlock = 0;
  uint32_t retired = 0;
  int predictor = 0, index = 0;
  bool buffering = true;
  uint8_t byteAt(unsigned byte) const {
    return uint8_t(words[(retired % capacity) * (blockBytes / 4) + byte / 4] >> (8 * (byte % 4)));
  }
public:
  uint32_t total = 0, blocks = 0, received = 0, played = 0, stalls = 0;
  void begin(uint32_t* storage, unsigned capacityBlocks, uint32_t samples) {
    words = storage; capacity = capacityBlocks; total = samples;
    blocks = samples / blockSamples + (samples % blockSamples != 0);
    received = retired = played = stalls = inBlock = 0; buffering = true;
  }
  unsigned freeBlocks() const { return capacity - (received - retired); }
  // The network task fills only free slots. Publishing whole blocks allows
  // an interrupted upload to resume at the first uncommitted block.
  void stage(uint32_t first, unsigned offset, const uint8_t* data, unsigned size) {
    while (size) {
      const unsigned address = ((first % capacity) * blockBytes + offset) % (capacity * blockBytes);
      const unsigned skip = address % 4, take = std::min(size, 4u - skip);
      uint32_t value = skip || take != 4 ? words[address / 4] : 0;
      for (unsigned i = 0; i < take; ++i) {
        const unsigned shift = 8 * (skip + i);
        value = (value & ~(uint32_t(255) << shift)) | (uint32_t(data[i]) << shift);
      }
      words[address / 4] = value;
      data += take; offset += take; size -= take;
    }
  }
  void commit(unsigned count) { received += count; }
  unsigned read(int16_t* output, unsigned count) {
    if (played == total) return 0;
    if (buffering && received < blocks && received - retired < (capacity + 1) / 2) return 0;
    buffering = false;
    unsigned written = 0;
    while (written < count && played < total && retired < received) {
      if (!inBlock) {
        predictor = int16_t(unsigned(byteAt(0)) | unsigned(byteAt(1)) << 8);
        index = std::min(88, int(byteAt(2)));
      } else {
        const unsigned nibble = inBlock - 1;
        const unsigned code = (byteAt(4 + nibble / 2) >> (4 * (nibble % 2))) & 15;
        const int step = steps[index];
        const int difference = (step >> 3) + ((code & 1) ? step >> 2 : 0) +
                               ((code & 2) ? step >> 1 : 0) + ((code & 4) ? step : 0);
        predictor = std::max(-32768, std::min(32767, predictor + ((code & 8) ? -difference : difference)));
        const int change[] = {-1,-1,-1,-1,2,4,6,8};
        index = std::max(0, std::min(88, index + change[code & 7]));
      }
      output[written++] = int16_t(predictor); ++played;
      if (++inBlock == blockSamples || played == total) { inBlock = 0; ++retired; }
    }
    if (retired == received && played < total) { buffering = true; ++stalls; }
    return written;
  }
};
}
