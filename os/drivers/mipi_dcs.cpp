#include "drivers/mipi_dcs.h"
#include "kernel/diagnostics.h"

#include <string.h>

namespace arclet::drivers {

namespace {
// Plain MIPI DCS, understood by ST7789, ILI9341 and ST7735 alike.
enum : uint8_t { SWRESET = 0x01, SLPOUT = 0x11, INVOFF = 0x20, INVON = 0x21, DISPOFF = 0x28, DISPON = 0x29,
                 CASET = 0x2A, RASET = 0x2B, RAMWR = 0x2C, RAMWRC = 0x3C, MADCTL = 0x36, COLMOD = 0x3A };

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

// Full-width rows. The window reaches the bottom of the panel, so rows that follow the
// previous ones only continue the write: five fewer blocking transactions per band, and
// the frame spends less time on the bus with two pictures on the screen.
bool MipiDcs::sendRows(int y, int rows, const void *px, size_t bytes) {
  const bool follows = y == next_row_ && !cfg_.st7735;  // ST7735 has no "memory write continue"
  next_row_ = -1;
  if (!follows) {
    const int x0 = cfg_.x_gap, x1 = x0 + cfg_.width - 1, y0 = y + cfg_.y_gap, y1 = cfg_.y_gap + cfg_.height - 1;
    const uint8_t ca[] = {uint8_t(x0 >> 8), uint8_t(x0), uint8_t(x1 >> 8), uint8_t(x1)};
    const uint8_t ra[] = {uint8_t(y0 >> 8), uint8_t(y0), uint8_t(y1 >> 8), uint8_t(y1)};
    if (!cmd(CASET, ca, 4) || !cmd(RASET, ra, 4)) return false;
  }
  if (!bus_->pixels(follows ? RAMWRC : RAMWR, px, bytes)) return false;
  next_row_ = y + rows;
  return true;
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
  if (cfg_.ili9341) {
    // Power, VCOM and gamma belong to the glass, not to the controller: a wrong VCOM flickers
    // and keeps a faint copy of the previous picture. Length-prefixed: command, count, data.
    // The scan direction (0xB6) stays as after reset, the boards' mirroring relies on it.
    static const uint8_t kCommon[] = {
        0xCF, 3, 0x00, 0xC1, 0x30,
        0xED, 4, 0x64, 0x03, 0x12, 0x81,
        0xE8, 3, 0x85, 0x00, 0x78,
        0xCB, 5, 0x39, 0x2C, 0x00, 0x34, 0x02,
        0xF7, 1, 0x20,
        0xEA, 2, 0x00, 0x00,
        0xF2, 1, 0x00,
        0x26, 1, 0x01,
    };
    static const uint8_t kTn[] = {
        0xC0, 1, 0x23, 0xC1, 1, 0x10,        // power
        0xC5, 2, 0x3E, 0x28, 0xC7, 1, 0x86,  // VCOM
        0xB1, 2, 0x00, 0x13,                 // 100 Hz
        0xE0, 15, 0x0F, 0x31, 0x2B, 0x0C, 0x0E, 0x08, 0x4E, 0xF1, 0x37, 0x07, 0x10, 0x03, 0x0E, 0x09, 0x00,
        0xE1, 15, 0x00, 0x0E, 0x14, 0x03, 0x11, 0x07, 0x31, 0xC1, 0x48, 0x08, 0x0F, 0x0C, 0x31, 0x36, 0x0F,
    };
    // ILI9341V on a 2.8" IPS glass: the module maker's values (lcdwiki MSP2833/MSP2834).
    static const uint8_t kIps[] = {
        0xC0, 1, 0x13, 0xC1, 1, 0x13,
        0xC5, 2, 0x22, 0x35, 0xC7, 1, 0xBD,
        0xB1, 2, 0x00, 0x1B,                 // 70 Hz
        0xE0, 15, 0x0F, 0x35, 0x31, 0x0B, 0x0E, 0x06, 0x49, 0xA7, 0x33, 0x07, 0x0F, 0x03, 0x0C, 0x0A, 0x00,
        0xE1, 15, 0x00, 0x0A, 0x0F, 0x04, 0x11, 0x08, 0x36, 0x58, 0x4D, 0x07, 0x10, 0x0C, 0x32, 0x34, 0x0F,
    };
    auto send = [this](const uint8_t *list, size_t size) {
      for (size_t i = 0; i < size; i += 2 + list[i + 1]) cmd(list[i], list + i + 2, list[i + 1]);
    };
    send(kCommon, sizeof kCommon);
    if (cfg_.invert_colors) send(kIps, sizeof kIps);  // only IPS glass needs inversion
    else send(kTn, sizeof kTn);
  }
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
    if (!sendRows(y0, rows, dst, size_t(rows) * w * 2)) {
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
