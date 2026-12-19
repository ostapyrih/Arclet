// Espressif QEMU's virtual RGB peripheral (ESP32 machine).
#pragma once
#include <string.h>

#include "hal/bus.h"
#include "hal/devices.h"
#include "hal/hal.h"
#include "kernel/diagnostics.h"

namespace arclet::drivers {
// RGB registers are common to Espressif's ESP32 and S3 QEMU machines.
class QemuPanel {
 public:
  static uint16_t *pixels() { return reinterpret_cast<uint16_t *>(0x20000000); }
  static void init(int w, int h) {
    regs()[1] = w << 16 | h;
    regs()[6] = 16;  // RGB565
    regs()[2] = 0;
    regs()[3] = regs()[1];  // exclusive end of update rectangle
    regs()[4] = reinterpret_cast<uintptr_t>(pixels());
  }
  static void refresh() { regs()[5] = 1; }
 private:
  static volatile uint32_t *regs() { return reinterpret_cast<volatile uint32_t *>(0x21000000); }
};

// The real OLED driver still owns the page buffers, display task and profiler.
// Translate its SH1106 page/column transactions to the emulator's framebuffer.
class QemuOledBus final : public hal::I2cBus {
 public:
  QemuOledBus(uint8_t addr, uint32_t hz) : addr_(addr), hz_(hz) {
    QemuPanel::init(hal::kMonoW, hal::kMonoH);
  }
  bool probe(uint8_t addr) override { return addr == addr_; }
  bool read(uint8_t, uint8_t, uint8_t *, size_t) override { return false; }
  void setClock(uint32_t hz) override { if (hz) hz_ = hz; }
  bool write(uint8_t addr, const uint8_t *prefix, size_t plen, const uint8_t *data, size_t n) override {
    if (!probe(addr) || plen != 1) return false;
    const uint32_t start = hal::micros();
    if (*prefix == 0 && n == 3 && (data[0] & 0xf8) == 0xb0) {
      page_ = data[0] & 7;
      col_ = (data[2] & 15) << 4 | (data[1] & 15);
    } else if (*prefix == 0x40) {
      for (size_t i = 0; i < n; ++i, ++col_) {
        const int x = col_ - 2;
        if (x < 0 || x >= hal::kMonoW) continue;
        for (int bit = 0; bit < 8; ++bit)
          QemuPanel::pixels()[(page_ * 8 + bit) * hal::kMonoW + x] = data[i] & (1 << bit) ? 0xffff : 0;
      }
      QemuPanel::refresh();
    }
    // Address, control and data bytes, each with one ACK bit.
    const uint32_t wire_us = uint32_t((2 + n) * 9000000u / hz_);
    while (hal::micros() - start < wire_us) {}
    return true;
  }
 private:
  uint8_t addr_;
  uint32_t hz_;
  int page_ = 0, col_ = 0;
};

class QemuDisplay final : public hal::DisplayDevice {
 public:
  QemuDisplay(int w, int h) : w_(w), h_(h) { QemuPanel::init(w, h); }
  bool begin() {
    slot_free_ = hal::semBinary(true);
    ready_ = hal::semBinary(false);
    if (slot_free_ && ready_ &&
        hal::taskSpawn("display", taskEntry, this, 4096, hal::kPrioDisplay, hal::kCoreSystem)) return true;
    if (slot_free_) hal::semDelete(slot_free_);
    if (ready_) hal::semDelete(ready_);
    return false;
  }
  const char *name() const override { return "QEMU RGB"; }
  bool color() const override { return true; }
  int width() const override { return w_; }
  int height() const override { return h_; }
  void presentMono(const uint8_t *frame) override {
    hal::semTake(slot_free_, hal::kForever);
    memcpy(mono_, frame, sizeof mono_);
    frame_ = {};
    hal::semGive(ready_);
  }
  void presentFrame(const engine::FrameRef &f) override {
    hal::semTake(slot_free_, hal::kForever);
    frame_ = f;
    hal::semGive(ready_);
  }
  void waitFrame() override {
    hal::semTake(slot_free_, hal::kForever);
    hal::semGive(slot_free_);
  }
 private:
  int w_, h_;
  uint8_t mono_[hal::kMonoBytes];
  engine::FrameRef frame_;
  hal::Sem *slot_free_, *ready_;
  static void taskEntry(void *arg) {
    auto &self = *static_cast<QemuDisplay *>(arg);
    for (;;) {
      hal::semTake(self.ready_, hal::kForever);
      self.render(self.mono_, self.frame_.pixels ? &self.frame_ : nullptr);
      hal::semGive(self.slot_free_);
    }
  }
  void render(const uint8_t *mono, const engine::FrameRef *f) {
    const uint32_t start = hal::micros();
    const int scale = f ? engine::frameScale(*f, width(), height()) : engine::fitScale(128, 64, width(), height());
    const bool capture = diagnostics::beginCapture(width(), height(), "rgb565-be");
    for (int y = 0; y < height(); ++y) {
      auto *row = QemuPanel::pixels() + y * width();
      if (f) engine::frameRowRgb565(*f, y, width(), height(), scale, 0, row);
      else engine::monoRowRgb565(mono, y, width(), height(), scale, 0xffff, 0, 0, row);
      if (capture) {
        uint8_t bytes[64];
        for (int x = 0; x < width();) {
          size_t n = 0;
          while (x < width() && n < sizeof bytes) {
            bytes[n++] = uint8_t(row[x] >> 8);
            bytes[n++] = uint8_t(row[x++]);
          }
          diagnostics::captureBytes(bytes, n);
        }
      }
    }
    QemuPanel::refresh();
    if (capture) diagnostics::endCapture();
    if (diagnostics::profiling()) diagnostics::frameRendered(start);
  }
};
}
