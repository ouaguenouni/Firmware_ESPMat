#pragma once
#include "PanelHardware.h"
#include "StandbyCard.h"

class StandbyPanel {
  MatrixPanel_I2S_DMA* panel=nullptr;
  Standby::Stage lastStage=Standby::Stage::card;
  unsigned lastPercent=0;
  char lastCode[7]={};
  bool drawn=false, temporary=false;
public:
  void attach(MatrixPanel_I2S_DMA& display, bool overlay=false) {
    panel = &display;
    temporary = overlay;
    drawn = false;
  }
  void dismiss() {
    // The other DMA buffer still holds the original frame, including static uploads.
    if (drawn && temporary) panel->flipDMABuffer();
    drawn = false;
  }
  void show(Standby::Stage stage,unsigned percent=0,const char* code=""){
    if(!panel || (drawn && stage==lastStage && percent==lastPercent && !strcmp(code,lastCode)))return;
    if (temporary) dismiss();
    Standby::render([this](int x,int y,unsigned ink){
      const auto& rgb=Standby::palette[ink];panel->drawPixelRGB888(x,y,rgb[0],rgb[1],rgb[2]);
    },stage,percent,code);
    panel->flipDMABuffer();
    lastStage=stage;lastPercent=percent;snprintf(lastCode,sizeof(lastCode),"%s",code);drawn=true;
  }
};
