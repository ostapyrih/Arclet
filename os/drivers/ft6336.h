// FT6336U capacitive touch panel on I2C, polled by a task of its own: a transfer takes
// most of a millisecond at 100 kHz, too long for the 1 kHz input sampler.
#pragma once
#include <atomic>

#include "boards/board.h"
#include "hal/bus.h"

namespace arclet::drivers {

class Ft6336 : public hal::TouchDevice {
 public:
  Ft6336(hal::I2cBus *bus, const TouchPanel &cfg, int width, int height)
      : bus_(bus), cfg_(cfg), width_(width), height_(height) {}
  bool begin();  // false = no answer
  bool read(int16_t *x, int16_t *y) override;
  void poll();  // one transfer

 private:
  static constexpr uint32_t kDown = 1u << 31;
  hal::I2cBus *bus_;
  const TouchPanel &cfg_;
  const int width_, height_;  // the display's, after rotation
  int errors_ = 0;
  std::atomic<uint32_t> point_{0};     // kDown | x << 16 | y
  std::atomic<bool> touched_{false};   // since the last read()
};

}  // namespace arclet::drivers
