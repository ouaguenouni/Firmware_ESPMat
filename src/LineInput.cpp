#include "LineInput.h"
#include <Arduino.h>
#include <driver/i2s.h>
#include <driver/adc.h>
#include <freertos/semphr.h>

namespace LineInput {
namespace {
constexpr auto port = I2S_NUM_0; // The classic ESP32 uses I2S1 for HUB75.
constexpr auto channel = ADC1_CHANNEL_6; // GPIO34 is on ADC1 and works alongside Wi-Fi.
SemaphoreHandle_t guard = nullptr;
bool installed = false, firstSample = true, spareValid = false;
uint16_t spare = 0;
int32_t baseline = 0;
int16_t convert(uint16_t word) {
  const int raw = word & 0xfff;
  if (firstSample) { baseline = raw * 256; firstSample = false; }
  baseline += (raw * 256 - baseline) / 256;
  return int16_t(std::max(-32768, std::min(32767, (raw - baseline / 256) * 16)));
}
}

bool start() {
  if (!guard) guard=xSemaphoreCreateMutex();
  if (!guard || xSemaphoreTake(guard, portMAX_DELAY) != pdTRUE) return false;
  if (!installed) {
    i2s_config_t config{};
    config.mode = i2s_mode_t(I2S_MODE_MASTER | I2S_MODE_RX | I2S_MODE_ADC_BUILT_IN);
    config.sample_rate = 22050;
    config.bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT;
    config.channel_format = I2S_CHANNEL_FMT_ONLY_LEFT;
    config.communication_format = I2S_COMM_FORMAT_STAND_MSB;
    config.intr_alloc_flags = ESP_INTR_FLAG_LEVEL1;
    config.dma_buf_count = 4;
    config.dma_buf_len = 256;
    if (i2s_driver_install(port, &config, 0, nullptr) == ESP_OK) {
      installed = i2s_set_adc_mode(ADC_UNIT_1, channel) == ESP_OK &&
                  adc1_config_channel_atten(channel, ADC_ATTEN_DB_12) == ESP_OK &&
                  i2s_adc_enable(port) == ESP_OK;
      if (!installed) i2s_driver_uninstall(port);
    }
    firstSample = true; spareValid = false;
  }
  xSemaphoreGive(guard);
  return installed;
}

size_t read(int16_t* samples, size_t limit) {
  if (!limit || !guard || xSemaphoreTake(guard, 0) != pdTRUE) return 0;
  size_t made = 0;
  if (installed) {
    if (spareValid) { samples[made++] = convert(spare); spareValid = false; }
    uint16_t words[64];
    while (made < limit) {
      // Preserve pair order in the classic ESP32's 16-bit mono DMA format.
      const size_t wanted = std::min(size_t(64), (limit - made + 1) & ~size_t(1));
      size_t bytes = 0;
      if (i2s_read(port, words, wanted * 2, &bytes, 0) != ESP_OK || bytes < 4) break;
      for (size_t i=0; i+1<bytes/2; i+=2) {
        samples[made++] = convert(words[i+1]);
        if (made < limit) samples[made++] = convert(words[i]);
        else { spare = words[i]; spareValid = true; }
      }
    }
  }
  xSemaphoreGive(guard);
  return made;
}

void stop() {
  if (!guard || xSemaphoreTake(guard, portMAX_DELAY) != pdTRUE) return;
  if (installed) {
    installed = false;
    i2s_adc_disable(port);
    i2s_driver_uninstall(port);
  }
  xSemaphoreGive(guard);
}
}
