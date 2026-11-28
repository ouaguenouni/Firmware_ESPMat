#pragma once
#include <cstdint>

// Three numeric components, each 0..999. The release packager uses the same format.
inline bool parseUpdateVersion(const char* text, uint32_t& value) {
  value = 0;
  if (!text) return false;
  for (unsigned part = 0; part < 3; ++part) {
    const char* start = text;
    unsigned number = 0;
    while (*text >= '0' && *text <= '9') {
      if (text - start == 3) return false;
      number = number * 10 + (*text++ - '0');
    }
    if (text == start || (text - start > 1 && *start == '0')) return false;
    value = value * 1000 + number;
    if (part < 2 && *text++ != '.') return false;
  }
  return *text == '\0';
}
