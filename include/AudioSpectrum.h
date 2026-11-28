#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace AudioSpectrum {
constexpr unsigned count = 256, bands = 16;
// Four-sample averaging precedes decimation from 44.1 kHz to 11.025 kHz.
// Bin spacing is 43 Hz. Index 128 is the Nyquist bin.
constexpr unsigned edges[bands + 1] = {1,2,3,4,5,7,9,12,16,21,27,36,47,61,79,101,129};

class Analyzer {
  float real[count], imag[count];
public:
  void analyze(const int16_t* pcm, uint8_t (&heights)[bands]) {
    int32_t sum = 0;
    for (unsigned i = 0; i < count; ++i) sum += pcm[i];
    const float mean = float(sum) / count;
    const float phase = 6.283185307f / (count - 1);
    const float stepCos = std::cos(phase), stepSin = std::sin(phase);
    float windowCos = 1, windowSin = 0;
    for (unsigned i = 0, rev = 0; i < count; ++i) {
      real[rev] = (pcm[i] - mean) * 0.5f * (1 - windowCos);
      imag[rev] = 0;
      const float nextCos = windowCos * stepCos - windowSin * stepSin;
      windowSin = windowSin * stepCos + windowCos * stepSin; windowCos = nextCos;
      unsigned bit = count / 2;
      while (bit && (rev & bit)) { rev ^= bit; bit >>= 1; }
      rev ^= bit;
    }
    for (unsigned size = 2; size <= count; size <<= 1) {
      const float angle = -6.283185307f / size;
      const float stepR = std::cos(angle), stepI = std::sin(angle);
      for (unsigned start = 0; start < count; start += size) {
        float wr = 1, wi = 0;
        for (unsigned a = start; a < start + size / 2; ++a) {
          const unsigned b = a + size / 2;
          const float r = wr * real[b] - wi * imag[b], im = wr * imag[b] + wi * real[b];
          real[b] = real[a] - r; imag[b] = imag[a] - im;
          real[a] += r; imag[a] += im;
          const float nextR = wr * stepR - wi * stepI;
          wi = wr * stepI + wi * stepR; wr = nextR;
        }
      }
    }
    constexpr float fullScale = 32768.0f * (count - 1) / 4;
    for (unsigned band = 0; band < bands; ++band) {
      float power = 0;
      for (unsigned i = edges[band]; i < edges[band + 1]; ++i)
        power = std::max(power, real[i] * real[i] + imag[i] * imag[i]);
      const float db = 10 * std::log10(std::max(1.0e-12f, power / (fullScale * fullScale)));
      heights[band] = uint8_t(std::max(0.0f, std::min(32.0f, (db + 54) * 32 / 54)));
    }
  }
};
}
