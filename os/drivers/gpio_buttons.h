// Buttons wired from a GPIO to GND (internal pull-ups). Raw contacts: the kernel's
// 1 kHz sampler debounces them.
#pragma once
#include "boards/board.h"
#include "hal/bus.h"
#include "hal/devices.h"

namespace arclet::drivers {

class GpioButtons : public hal::InputDevice {
 public:
  GpioButtons(const ButtonPin *pins, int count) : pins_(pins), count_(count) {
    for (int i = 0; i < count_; i++) {
      hal::gpioInput(pins_[i].gpio, true);
      mask_ |= pins_[i].button;
    }
  }
  const char *name() const override { return "buttons"; }
  uint32_t buttonsAvailable() const override { return mask_; }
  uint32_t read() override {
    uint32_t down = 0;
    for (int i = 0; i < count_; i++)
      if (!hal::gpioRead(pins_[i].gpio)) down |= pins_[i].button;
    return down;
  }

 private:
  const ButtonPin *pins_;
  int count_;
  uint32_t mask_ = 0;
};

}  // namespace arclet::drivers
