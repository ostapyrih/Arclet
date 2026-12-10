#include "display/display.h"

#include "display/color_display.h"
#include "display/mono_display.h"

namespace arclet::display {

namespace {
bool g_color = false;
}

bool begin(const HardwareProfile &hw) {
  g_color = hw.display == DisplayKind::ST7789_SPI;
  return g_color ? color::begin(hw) : arclet::display::beginMono(hw);
}

uint32_t displayClass() { return g_color ? ARC_DISPLAY_COLOR : ARC_DISPLAY_MONO; }

void presentMono(const uint8_t *frame) {
  if (g_color) color::presentMono(frame);
  else present(frame);
}

void presentFrame(const engine::FrameRef &f) {
  if (g_color) color::presentFrame(f);
  // Mono displays get canvas frames already dithered through presentMono.
}

void recoverAfterKill() {
  if (g_color) color::recoverAfterKill();
  else recoverMonoAfterKill();
}

void setMonoTheme(uint16_t fg, uint16_t bg) { color::setTheme(fg, bg); }

}  // namespace arclet::display
