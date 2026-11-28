#pragma once
#include <cstddef>
#include <cstdint>

namespace LineInput {
// The main loop owns the driver. The A2DP callback reads the DMA queue without waiting.
bool start();
void stop();
size_t read(int16_t* samples, size_t capacity);
}
