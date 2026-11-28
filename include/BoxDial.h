#pragma once
#include "BoxThemes.h"
#include "PanelHardware.h"
#include <Preferences.h>
namespace BoxDial {
void begin(Preferences&,MatrixPanel_I2S_DMA&);
BoxThemes::Theme theme();
bool choose(const String&);
void network();
void draw();
}
