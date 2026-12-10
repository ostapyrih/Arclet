// Monochrome 128x64 output (SH1106 / SSD1306 over I2C).
// The frame is sent by a task on core 0, so the game on core 1 keeps drawing.
#pragma once
#include <stdint.h>
#include "hal/profile.h"

namespace arclet::display {

constexpr int kWidth = 128;
constexpr int kHeight = 64;
constexpr int kFrameBytes = kWidth * kHeight / 8;  // Arduboy layout: 8 vertical px per byte

bool beginMono(const HardwareProfile &hw);

// Hands a finished frame to the display task. Blocks only while the previous
// frame has not been picked up yet: that is the natural frame-rate limit.
void present(const uint8_t *frame);

// After a game task was killed it may have been inside present(): make the
// frame slot usable again.
void recoverMonoAfterKill();

// Applied by the display task before the next frame.
void setBusClock(uint32_t hz);

struct Stats {
  uint32_t frames_sent;
  uint32_t last_send_us;  // time to push one full frame over the bus
};
Stats stats();

}  // namespace arclet::display
