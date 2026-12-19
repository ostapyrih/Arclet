#include "drivers/analog_sticks.h"

#include "hal/bus.h"

namespace arclet::drivers {

namespace {
constexpr int kDeadZone = 2600;     // of 32767, ~8 %
constexpr int kPress = 16384;
constexpr int kRelease = 12288;

uint32_t direction(int value, uint32_t held, uint32_t negative, uint32_t positive) {
  if (value <= -(held & negative ? kRelease : kPress)) return negative;
  if (value >= (held & positive ? kRelease : kPress)) return positive;
  return 0;
}
}  // namespace

AnalogSticks::AnalogSticks(const Sticks &cfg) : cfg_(cfg) {
  const int8_t pins[4] = {cfg.lx, cfg.ly, cfg.rx, cfg.ry};
  for (int i = 0; i < 4; i++) {
    pin_[i] = i < cfg.count * 2 ? pins[i] : -1;
    int sum = 0, n = 0;
    for (int k = 0; pin_[i] >= 0 && k < 16; k++) {
      const int v = hal::adcRead(pin_[i]);
      if (v >= 0) sum += v, n++;
    }
    center_[i] = n ? sum / n : 2048;  // sticks rest at the centre when the console starts
    lo_[i] = center_[i] - cfg_.initial_span;
    hi_[i] = center_[i] + cfg_.initial_span;
  }
}

uint32_t AnalogSticks::read() {
  // One ADC conversion per 1 ms input tick keeps even four axes up to date.
  const int i = next_axis_;
  if (++next_axis_ >= axesAvailable()) next_axis_ = 0;
  sampled_[i] = sampleAxis(i);
  if (cfg_.left_as_dpad) {
    directions_ = direction(axis(0), directions_, BTN_LEFT, BTN_RIGHT) |
                  direction(axis(1), directions_, BTN_UP, BTN_DOWN);
  }
  return directions_;
}

int16_t AnalogSticks::axis(int i) {
  return i >= 0 && i < axesAvailable() ? sampled_[i].load() : 0;
}

int16_t AnalogSticks::sampleAxis(int i) {
  if (pin_[i] < 0) return 0;
  const int v = hal::adcRead(pin_[i]);
  if (v < 0) return 0;
  if (v < lo_[i]) lo_[i] = v;
  if (v > hi_[i]) hi_[i] = v;
  const int d = v - center_[i];
  int out = d >= 0 ? d * 32767 / (hi_[i] - center_[i]) : d * 32767 / (center_[i] - lo_[i]);
  if (out > -kDeadZone && out < kDeadZone) return 0;
  // Rescale outside the dead zone so small moves still start at 0.
  out = out > 0 ? (out - kDeadZone) * 32767 / (32767 - kDeadZone) : (out + kDeadZone) * 32767 / (32767 - kDeadZone);
  if (cfg_.invert_y && (i & 1)) out = -out;
  if (cfg_.invert_x && !(i & 1)) out = -out;
  return int16_t(out);
}

}  // namespace arclet::drivers
