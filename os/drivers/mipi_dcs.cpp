#include "drivers/mipi_dcs.h"
#include "kernel/diagnostics.h"

#include <string.h>

namespace arclet::drivers {

namespace {
// Plain MIPI DCS, understood by ST7789, ILI9341 and ST7735 alike.
enum : uint8_t { SWRESET = 0x01, SLPOUT = 0x11, INVOFF = 0x20, INVON = 0x21, DISPOFF = 0x28, DISPON = 0x29,
                 CASET = 0x2A, RASET = 0x2B, RAMWR = 0x2C, MADCTL = 0x36, COLMOD = 0x3A };

// Swaps the band's pixels to the panel's big-endian order and hashes them (FNV-1a).
uint32_t finishBand(uint16_t *p, int n) {
  uint32_t h = 2166136261u;
  for (int i = 0; i < n; i++) {
    const uint32_t c = p[i];
    p[i] = uint16_t((c >> 8) | (c << 8));
    h = (h ^ c) * 16777619u;
  }
  return h;
}

// After a frame that took `busy_us` of processor time and `idle_us` of waiting for the
// panel: how long to sleep so that the tasks below this one get a fifth of the core.
uint32_t restMs(uint32_t busy_us, uint32_t idle_us) {
  const uint32_t share = busy_us / 4;
  return share > idle_us ? (share - idle_us + 999) / 1000 : 0;
}
}  // namespace

void MipiDcs::onDmaDone(void *self) { hal::semGiveFromIsr(static_cast<MipiDcs *>(self)->dma_free_); }

bool MipiDcs::sendRect(int x, int y, int w, int h, const void *px, size_t bytes) {
  const int x0 = x + cfg_.x_gap, x1 = x0 + w - 1, y0 = y + cfg_.y_gap, y1 = y0 + h - 1;
  const uint8_t ca[] = {uint8_t(x0 >> 8), uint8_t(x0), uint8_t(x1 >> 8), uint8_t(x1)};
  const uint8_t ra[] = {uint8_t(y0 >> 8), uint8_t(y0), uint8_t(y1 >> 8), uint8_t(y1)};
  return cmd(CASET, ca, 4) && cmd(RASET, ra, 4) && bus_->pixels(RAMWR, px, bytes);
}

void MipiDcs::initPanel() {
  if (cfg_.rst >= 0) {
    hal::gpioOutput(cfg_.rst, false);
    hal::delayMs(10);
    hal::gpioWrite(cfg_.rst, true);
  } else {
    cmd(SWRESET);
  }
  hal::delayMs(120);
  cmd(SLPOUT);
  hal::delayMs(120);
  const uint8_t colmod = cfg_.st7735 ? 0x05 : 0x55;  // 16 bpp RGB565
  cmd(COLMOD, &colmod, 1);
  const uint8_t madctl = uint8_t((cfg_.mirror_y ? 0x80 : 0) | (cfg_.mirror_x ? 0x40 : 0) |
                                 (cfg_.swap_xy ? 0x20 : 0) | (cfg_.bgr ? 0x08 : 0));
  cmd(MADCTL, &madctl, 1);
  cmd(cfg_.invert_colors ? INVON : INVOFF);
  cmd(DISPOFF);
}

bool MipiDcs::begin(hal::SpiPanelBus *bus) {
  bus_ = bus;
  if (!bus_) return false;
  dma_free_ = hal::semCounting(2, 2);
  if (cfg_.backlight >= 0) hal::gpioOutput(cfg_.backlight, false);
  initPanel();
  for (auto &b : line_) {
    b = static_cast<uint16_t *>(hal::allocDma(size_t(cfg_.width) * kBandRows * 2));
    if (!b) return false;
  }
  slot_free_ = hal::semBinary(true);
  ready_ = hal::semBinary(false);
  if (cfg_.backlight >= 0 && cfg_.backlight_pwm_hz) {
    backlight_pwm_ = hal::backlightPwmBegin(cfg_.backlight, cfg_.backlight_pwm_hz);
    if (!backlight_pwm_) hal::gpioOutput(cfg_.backlight, false);
  }
  task_ = hal::taskSpawn("display", taskEntry, this, 4096, hal::kPrioDisplay, hal::kCoreSystem);
  return task_ != nullptr;
}

void MipiDcs::render(const Job &j) {
  const int w = cfg_.width, h = cfg_.height;
  const bool capture = diagnostics::beginCapture(w, h, "rgb565-be");
  bool complete = true;
  for (int band = 0; band * kBandRows < h; band++) {
    const int y0 = band * kBandRows, rows = (h - y0) < kBandRows ? h - y0 : kBandRows;
    const uint32_t waiting = hal::micros();
    hal::semTake(dma_free_, hal::kForever);  // a free line buffer
    const uint32_t started = hal::micros();
    idle_us_ += started - waiting;
    uint16_t *dst = line_[next_line_];
    for (int r = 0; r < rows; r++) {
      const int y = y0 + r;
      const int source_y = cfg_.flip_frame_y ? h - 1 - y : y;
      uint16_t *row = dst + r * w;
      if (j.mono) {
        const int s = engine::fitScale(128, 64, w, h);
        engine::monoRowRgb565(j.mono_frame, source_y, w, h, s, fg_, bg_, border_, row);
      } else {
        const int s = engine::frameScale(j.frame, w, h);
        engine::frameRowRgb565(j.frame, source_y, w, h, s, border_, row);
      }
    }
    const uint32_t hh = finishBand(dst, rows * w);
    busy_us_ += hal::micros() - started;
    if (capture) diagnostics::captureBytes(reinterpret_cast<const uint8_t *>(dst), rows * w * 2);
    if (hash_valid_ && band < kMaxBands && band_hash_[band] == hh) {
      hal::semGive(dma_free_);  // unchanged: nothing to send
      continue;
    }
    if (!sendRect(0, y0, w, rows, dst, size_t(rows) * w * 2)) {
      // No ISR will release an unqueued buffer. Keep its slot and the old
      // hash so the next present retries the band, even for a static frame.
      hal::semGive(dma_free_);
      complete = false;
      continue;
    }
    if (band < kMaxBands) band_hash_[band] = hh;
    next_line_ ^= 1;
  }
  // An incomplete first pass (also after setTheme) has uninitialized hashes.
  if (complete) hash_valid_ = true;
  if (capture) diagnostics::endCapture();
}

void MipiDcs::taskEntry(void *self) { static_cast<MipiDcs *>(self)->loop(); }

void MipiDcs::loop() {
  for (;;) {
    hal::semTake(ready_, hal::kForever);
    const bool profile = diagnostics::profiling();
    const uint32_t start = profile ? hal::micros() : 0;
    busy_us_ = idle_us_ = 0;
    render(work_);
    if (!panel_on_) {
      cmd(DISPON);  // the command waits for the initial pixel transfers to finish
      panel_on_ = true;
      applyBacklight();
    }
    if (profile && diagnostics::profiling()) diagnostics::frameRendered(start);
    hal::semGive(slot_free_);
    // Unchanged bands never wait for the panel. Without a pause a screen redrawn at 60 FPS
    // holds the core, and Wi-Fi and downloads on it stand still.
    if (const uint32_t rest = restMs(busy_us_, idle_us_)) hal::delayMs(rest);
  }
}

void MipiDcs::submit(const Job &j) {
  if (!task_) return;
  hal::semTake(slot_free_, hal::kForever);  // the previous frame has been sent
  // Canvas frames are read in place: the engine keeps them until the next present.
  work_.mono = j.mono;
  if (j.mono) memcpy(work_.mono_frame, j.mono_frame, hal::kMonoBytes);
  else work_.frame = j.frame;
  hal::semGive(ready_);
}

void MipiDcs::presentMono(const uint8_t *frame) {
  static Job j;
  j.mono = true;
  memcpy(j.mono_frame, frame, hal::kMonoBytes);
  submit(j);
}

void MipiDcs::presentFrame(const engine::FrameRef &f) {
  static Job j;
  j.mono = false;
  j.frame = f;
  submit(j);
}

void MipiDcs::waitFrame() {
  if (!task_) return;
  hal::semTake(slot_free_, hal::kForever);
  hal::semGive(slot_free_);
}

void MipiDcs::setTheme(uint16_t fg, uint16_t bg) {
  // The renderer must finish before its theme and band cache change, and a system app may
  // present its next frame from the other core meanwhile: hold the slot.
  if (task_) hal::semTake(slot_free_, hal::kForever);
  fg_ = fg;
  bg_ = bg;
  hash_valid_ = false;
  if (task_) hal::semGive(slot_free_);
}

void MipiDcs::setBrightness(uint8_t level) {
  if (cfg_.backlight < 0) return;
  // Serialize with the display task's first-frame backlight enable.
  if (task_) hal::semTake(slot_free_, hal::kForever);
  brightness_ = level;
  if (panel_on_) applyBacklight();
  if (task_) hal::semGive(slot_free_);
}

void MipiDcs::applyBacklight() {
  if (backlight_pwm_) hal::backlightPwmWrite(brightness_);
  else if (cfg_.backlight >= 0) hal::gpioWrite(cfg_.backlight, brightness_ > 0);
}

}  // namespace arclet::drivers
