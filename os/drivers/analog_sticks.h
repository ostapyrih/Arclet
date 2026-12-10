// Analog sticks on ADC pins (Arclet H1: Hall-effect sticks). Calibration is not
// tied to voltages (hardware spec 3): the centre is measured at start-up and the
// range grows to whatever the stick reaches. Axes: -32767..32767, small dead zone.
#pragma once
#include "boards/board.h"
#include "hal/devices.h"

namespace arclet::drivers {

class AnalogSticks : public hal::InputDevice {
 public:
  explicit AnalogSticks(const Sticks &cfg);
  const char *name() const override { return "sticks"; }
  uint32_t buttonsAvailable() const override { return 0; }  // stick presses come from the expander
  uint8_t axesAvailable() const override { return uint8_t(cfg_.count * 2); }
  uint32_t read() override { return 0; }
  int16_t axis(int i) override;

 private:
  const Sticks &cfg_;
  int8_t pin_[4];
  int center_[4], lo_[4], hi_[4];
};

}  // namespace arclet::drivers
