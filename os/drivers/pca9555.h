// PCA9555 / TCA9555: 16 inputs over I2C (Arclet H1: d-pad, A B X Y, shoulders,
// START, SELECT, stick presses). Buttons pull inputs low. With the INT line wired,
// the chip is read only after a change; otherwise every 1 kHz sample.
#pragma once
#include "boards/board.h"
#include "hal/bus.h"
#include "hal/devices.h"

namespace arclet::drivers {

class Pca9555 : public hal::InputDevice {
 public:
  Pca9555(hal::I2cBus *bus, const I2cExpander &cfg);
  bool begin();  // false = chip not answering
  const char *name() const override { return "PCA9555"; }
  uint32_t buttonsAvailable() const override { return ok_ ? mask_ : 0; }
  bool connected() const override { return ok_; }
  uint32_t read() override;

 private:
  hal::I2cBus *bus_;
  const I2cExpander &cfg_;
  uint32_t mask_ = 0, last_ = 0;
  bool ok_ = false, first_ = true;
};

}  // namespace arclet::drivers
