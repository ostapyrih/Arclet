#include "drivers/pca9555.h"

namespace arclet::drivers {

namespace {
constexpr uint8_t kRegInput0 = 0x00, kRegConfig0 = 0x06;
}

Pca9555::Pca9555(hal::I2cBus *bus, const I2cExpander &cfg) : bus_(bus), cfg_(cfg) {
  for (uint32_t b : cfg_.map) mask_ |= b;
}

bool Pca9555::begin() {
  if (!bus_ || !bus_->probe(cfg_.addr)) return false;
  const uint8_t all_inputs[2] = {0xFF, 0xFF};  // the power-on default, set anyway
  const uint8_t reg = kRegConfig0;
  if (!bus_->write(cfg_.addr, &reg, 1, all_inputs, 2)) return false;
  if (cfg_.int_pin >= 0) hal::gpioInput(cfg_.int_pin, true);
  ok_ = true;
  return true;
}

uint32_t Pca9555::read() {
  if (!ok_) return 0;
  // INT goes low on any input change and clears when the inputs are read.
  if (!first_ && cfg_.int_pin >= 0 && hal::gpioRead(cfg_.int_pin)) return last_;
  uint8_t in[2];
  if (!bus_->read(cfg_.addr, kRegInput0, in, 2)) return last_;
  first_ = false;
  const uint16_t low = uint16_t(~(in[0] | in[1] << 8));  // pressed = low
  uint32_t down = 0;
  for (int i = 0; i < 16; i++)
    if (low & (1u << i)) down |= cfg_.map[i];
  last_ = down;
  return down;
}

}  // namespace arclet::drivers
