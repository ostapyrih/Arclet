// Virtual contacts feed the normal 1 kHz sampler, debounce and HOME combo.
// Terminal key pulses release independently so chords and diagonals work.
#pragma once
#include <atomic>
#include "boards/board.h"

namespace arclet::drivers {
class QemuInput final : public hal::InputDevice {
 public:
  QemuInput() {
    const BoardDesc &d = boardDesc();
    for (int i = 0; i < d.button_count; ++i) buttons_ |= d.buttons[i].button;
    for (auto button : d.expander.map) buttons_ |= button;
#if defined(ARCLET_STUDIO_S3)
    buttons_ |= BTN_HOME;  // Studio shortcut; never reported to games.
#endif
    if (d.sticks.left_as_dpad) buttons_ |= BTN_UP | BTN_DOWN | BTN_LEFT | BTN_RIGHT;
  }
  const char *name() const override { return "Studio keyboard"; }
  uint32_t buttonsAvailable() const override { return buttons_; }
  uint8_t axesAvailable() const override { return boardDesc().sticks.count * 2; }
  uint32_t read() override {
    uint32_t held = 0, now = hal::millis();
    for (int i = 0; i < 17; ++i)
      if (active(release_[i].load(), now)) held |= 1u << i;
    if (boardDesc().sticks.left_as_dpad) {
      const int16_t x = axis(0), y = axis(1);
      if (x < 0) held |= BTN_LEFT;
      if (x > 0) held |= BTN_RIGHT;
      if (y < 0) held |= BTN_UP;
      if (y > 0) held |= BTN_DOWN;
    }
    return held;
  }
  int16_t axis(int i) override {
    const uint32_t pulse = axes_[i].load();
    return active(pulse & ~1u, hal::millis()) ? (pulse & 1 ? 32767 : -32767) : 0;
  }
  void key(int byte) {
    constexpr char core[] = "UDLRAB";
    for (int i = 0; i < 6; ++i)
      if (byte == core[i]) byte = 0x80 + i;
    if (boardDesc().sticks.left_as_dpad && byte >= 0x80 && byte <= 0x83) {
      // Directions and stick keys both move the same virtual stick.
      constexpr int axes[] = {0x92, 0x93, 0x90, 0x91};
      byte = axes[byte - 0x80];
    }
    if (byte >= 0x80 && byte < 0x90 && (buttons_ & (1u << (byte - 0x80))))
      release_[byte - 0x80].store(hal::millis() + 150);
    if (byte == 0x98 && (buttons_ & BTN_HOME))
      release_[16].store(hal::millis() + 150);
    if (byte >= 0x90 && byte < 0x90 + 2 * axesAvailable())
      axes_[(byte - 0x90) / 2].store(((hal::millis() + 150) & ~1u) | (byte & 1));
  }
 private:
  static bool active(uint32_t until, uint32_t now) {
    const int32_t left = int32_t(until - now);
    return until && left > 0 && left <= 150;
  }
  uint32_t buttons_ = 0;
  std::atomic<uint32_t> release_[17]{};
  std::atomic<uint32_t> axes_[4]{};
};
inline QemuInput &qemuInput() {
  static QemuInput input;
  return input;
}
}  // namespace arclet::drivers
