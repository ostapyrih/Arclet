// SPI colour display (ST7789) through esp_lcd, driven by a task on core 0 (spec 2.6):
// frames are converted row band by row band (palette -> RGB565, integer scale)
// into two small DMA buffers; bands that did not change are not sent.
#pragma once
#include "engine/gfx.h"
#include "hal/profile.h"

namespace arclet::display::color {
bool begin(const HardwareProfile &hw);
void presentMono(const uint8_t *frame);
void presentFrame(const engine::FrameRef &f);
void recoverAfterKill();
void setTheme(uint16_t fg, uint16_t bg);
}
