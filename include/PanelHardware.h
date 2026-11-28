#pragma once
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <driver/gpio.h>
#include <rom/gpio.h>
#include <soc/gpio_sig_map.h>

namespace PanelHardware {
constexpr bool clockPhase=true;
constexpr uint8_t clockDivider=2, latchBlanking=1;
inline HUB75_I2S_CFG config(){
  HUB75_I2S_CFG config(64, 32, 1);
  config.gpio.r1 = 25;
  // Correct the green/blue order observed on this Matrix Studio panel.
  config.gpio.g1 = 27;
  config.gpio.b1 = 26;
  config.gpio.r2 = 14;
  config.gpio.g2 = 13;
  config.gpio.b2 = 12;
  config.gpio.a = 23;
  config.gpio.b = 19;
  config.gpio.c = 5;
  config.gpio.d = 17;
  config.gpio.e = -1;
  config.gpio.lat = 4;
  config.gpio.oe = 15;
  config.gpio.clk = 16;
  config.driver = HUB75_I2S_CFG::SHIFTREG; // Validated with this panel.
  config.clkphase = clockPhase;
  // Match DMA refresh calculations to the selected startup output. This version's
  // classic ESP32 bus driver needs the actual divider override after begin().
  config.i2sspeed = static_cast<HUB75_I2S_CFG::clk_speed>(40000000 / clockDivider);
  config.latch_blanking = latchBlanking;
  config.double_buff = true;
  config.setPixelColorDepthBits(PIXEL_COLOR_DEPTH_BITS);
  return config;
}
inline void clock(MatrixPanel_I2S_DMA& panel,bool phase,uint8_t divider){
  const int signal=ESP32_I2S_DEVICE==I2S_NUM_0?I2S0O_WS_OUT_IDX:I2S1O_WS_OUT_IDX;
  gpio_matrix_out(panel.getCfg().gpio.clk,signal,phase,false);
  getDev()->clkm_conf.clkm_div_num=divider;
}
}
