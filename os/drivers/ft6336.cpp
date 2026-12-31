#include "drivers/ft6336.h"

#include "hal/hal.h"

namespace arclet::drivers {

namespace {
constexpr uint8_t kRegPoints = 0x02;  // the number of fingers, then X and Y of the first
constexpr int kLostAfter = 5;         // failed transfers in a row: the finger counts as lifted

int clamp(int v, int high) { return v < 0 ? 0 : v > high ? high : v; }
}  // namespace

bool Ft6336::begin() {
  // The chip starts about 300 ms after power.
  bool found = false;
  for (int i = 0; bus_ && i < 10 && !(found = bus_->probe(cfg_.addr)); i++) hal::delayMs(40);
  if (!found) return false;
  return hal::taskSpawn("touch", [](void *self) {
    for (auto *touch = static_cast<Ft6336 *>(self);;) {
      touch->poll();
      hal::delayMs(10);
    }
  }, this, 3072, hal::kPrioDisplay - 1, hal::kCoreSystem) != nullptr;
}

void Ft6336::poll() {
  uint8_t r[5];
  if (!bus_->read(cfg_.addr, kRegPoints, r, sizeof r)) {
    if (++errors_ >= kLostAfter) point_ = point_ & ~kDown;
    return;
  }
  errors_ = 0;
  const int fingers = r[0] & 15;
  if (fingers < 1 || fingers > 2) {  // 15: the chip has not measured yet
    point_ = point_ & ~kDown;
    return;
  }
  int x = (r[1] & 15) << 8 | r[2], y = (r[3] & 15) << 8 | r[4];
  if (cfg_.swap_xy) { const int t = x; x = y; y = t; }
  if (cfg_.invert_x) x = width_ - 1 - x;
  if (cfg_.invert_y) y = height_ - 1 - y;
  point_ = kDown | uint32_t(clamp(x, width_ - 1)) << 16 | uint32_t(clamp(y, height_ - 1));
  touched_ = true;
}

bool Ft6336::read(int16_t *x, int16_t *y) {
  // A tap that came and went between two frames is still reported once.
  const bool touched = touched_.exchange(false);
  const uint32_t p = point_;
  *x = int16_t(p >> 16 & 0x7FFF);
  *y = int16_t(p & 0xFFFF);
  return touched || (p & kDown);
}

}  // namespace arclet::drivers
