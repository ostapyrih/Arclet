// Minimal drawing into a 128x64 Arduboy-layout frame. Temporary: the Engine API
// (runtime/) replaces this once the canvas/palette pipeline lands.
#pragma once
#include <stdint.h>
#include <string.h>
#include "display/mono_display.h"

namespace arclet::display {

struct MonoCanvas {
  uint8_t buf[kFrameBytes];

  void clear() { memset(buf, 0, sizeof(buf)); }

  void pixel(int x, int y, bool on = true) {
    if (x < 0 || y < 0 || x >= kWidth || y >= kHeight) return;
    uint8_t &b = buf[(y >> 3) * kWidth + x];
    const uint8_t m = 1 << (y & 7);
    b = on ? (b | m) : (b & ~m);
  }

  void fillRect(int x, int y, int w, int h, bool on = true) {
    for (int j = y; j < y + h; j++)
      for (int i = x; i < x + w; i++) pixel(i, j, on);
  }

  void rect(int x, int y, int w, int h) {
    for (int i = x; i < x + w; i++) { pixel(i, y); pixel(i, y + h - 1); }
    for (int j = y; j < y + h; j++) { pixel(x, j); pixel(x + w - 1, j); }
  }
};

}  // namespace arclet::display
