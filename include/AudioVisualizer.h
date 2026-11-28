#pragma once
#include "AudioSpectrum.h"
#include <cstring>

namespace AudioVisualizer {
constexpr unsigned width = 64, height = 32, bins = AudioSpectrum::bands;
enum class Mode : uint8_t { Bars, Mirror, Waterfall, Scope };
inline const char* name(Mode mode) {
  static const char* const names[] = {"bars", "mirror", "waterfall", "scope"};
  return names[unsigned(mode)];
}
inline bool parse(const char* text, Mode& mode) {
  for (unsigned i = 0; i <= unsigned(Mode::Scope); ++i)
    if (!strcmp(text, name(Mode(i)))) { mode = Mode(i); return true; }
  return false;
}
constexpr uint16_t rgb(int r, int g, int b) {
  return uint16_t(((r & 248) << 8) | ((g & 252) << 3) | (b >> 3));
}
constexpr uint16_t waterfallColors[] = {
  0, rgb(9,16,35), rgb(15,25,63), rgb(23,39,91), rgb(24,55,110), rgb(16,79,121),
  rgb(12,103,126), rgb(14,130,129), rgb(35,156,115), rgb(79,178,98), rgb(133,193,79),
  rgb(185,202,71), rgb(226,195,67), rgb(250,170,69), rgb(255,199,117), rgb(255,242,206)
};

class State {
  uint8_t history[height][bins] = {};
  unsigned newest = 0;
  void waveform(const int16_t* pcm) {
    int sum = 0, peak = 8192;
    for (unsigned i = 0; i < AudioSpectrum::count; ++i) sum += pcm[i];
    const int mean = sum / int(AudioSpectrum::count);
    for (unsigned i = 0; i < AudioSpectrum::count; ++i)
      peak = std::max(peak, std::abs(int(pcm[i]) - mean));
    unsigned start = 0;
    for (unsigned i = 1; i < 64; ++i)
      if (pcm[i-1] <= mean && pcm[i] > mean) { start = i; break; }
    for (unsigned x = 0; x < width; ++x)
      trace[x] = uint8_t(16 - (int(pcm[start + 3*x]) - mean) * 15 / peak);
  }
public:
  uint8_t levels[bins] = {}, trace[width] = {};
  State() { clear(); }
  void clear() {
    memset(history, 0, sizeof(history)); memset(levels, 0, sizeof(levels));
    memset(trace, 16, sizeof(trace)); newest = 0;
  }
  uint8_t heat(unsigned row, unsigned band) const { return history[(newest + row) % height][band]; }
  void advance(const uint8_t (&spectrum)[bins], const int16_t* pcm) {
    newest = (newest + height - 1) % height;
    for (unsigned i = 0; i < bins; ++i) {
      levels[i] = uint8_t(std::max(int(spectrum[i]), std::max(0, int(levels[i])-3)));
      history[newest][i] = uint8_t(std::min(15u, (unsigned(spectrum[i])+1)/2));
    }
    if (pcm) waveform(pcm); else memset(trace, 16, sizeof(trace));
  }
  template<class Matrix> void draw(Matrix& panel, Mode mode) const {
    panel.fillScreen(0);
    if (mode == Mode::Waterfall) {
      for (unsigned y = 0; y < height; ++y)
        for (unsigned b = 0; b < bins; ++b)
          if (heat(y,b)) panel.drawFastHLine(b*4, y, 4, waterfallColors[heat(y,b)]);
    } else if (mode == Mode::Scope) {
      for (unsigned x = 0; x < width; x += 8) panel.drawFastVLine(x,0,height,rgb(18,35,40));
      for (unsigned y = 8; y < height; y += 8) panel.drawFastHLine(0,y,width,rgb(18,35,40));
      for (unsigned x = 0; x < width; ++x) {
        const uint8_t a = trace[x ? x-1 : x], b = trace[x];
        panel.drawFastVLine(x, std::min(a,b), std::abs(int(a)-b)+1, rgb(115,255,186));
      }
    } else {
      for (unsigned b = 0; b < bins; ++b) {
        if (mode == Mode::Mirror) {
          for (int h = 0; h < (levels[b]+1)/2; ++h) {
            panel.drawFastHLine(b*4,15-h,3,rgb(125+8*h,52+3*h,186+4*h));
            panel.drawFastHLine(b*4,16+h,3,rgb(26+3*h,166+5*h,208+3*h));
          }
        } else {
          for (int h = 0; h < levels[b]; ++h)
            panel.drawFastHLine(b*4,31-h,3,rgb(32+7*h,225-4*h,195-5*h));
        }
      }
    }
  }
};
}
