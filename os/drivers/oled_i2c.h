// SH1106 / SSD1306 128x64 mono OLED on an I2C bus. Portable: only hal/ is used.
// Frames are sent by a task on the system core, so the game keeps drawing.
#pragma once
#include "hal/bus.h"
#include "hal/devices.h"
#include "hal/hal.h"

namespace arclet::drivers {

class OledI2c : public hal::DisplayDevice {
 public:
  OledI2c(hal::I2cBus *bus, uint8_t addr, bool sh1106) : bus_(bus), addr_(addr), sh1106_(sh1106) {}
  bool begin();  // probes the panel, initialises it, starts the task

  const char *name() const override { return sh1106_ ? "SH1106" : "SSD1306"; }
  bool color() const override { return false; }
  int width() const override { return hal::kMonoW; }
  int height() const override { return hal::kMonoH; }
  void presentMono(const uint8_t *frame) override;
  void presentFrame(const engine::FrameRef &) override {}  // the engine dithers to mono first
  void recoverAfterKill() override;
  void setBrightness(uint8_t level) override;
  void setBusClock(uint32_t hz) override { clock_request_ = hz; }
  Stats stats() const override { return {frames_sent_, last_send_us_}; }

 private:
  static void taskEntry(void *self);
  void loop();
  void command(const uint8_t *cmds, size_t n);
  void sendFrame(const uint8_t *fb);
  void init();

  hal::I2cBus *bus_;
  uint8_t addr_;
  bool sh1106_;
  uint8_t pending_[hal::kMonoBytes], sending_[hal::kMonoBytes], shown_[hal::kMonoBytes];
  bool shown_valid_ = false;
  hal::Sem *slot_free_ = nullptr, *ready_ = nullptr;
  hal::Task *task_ = nullptr;
  volatile uint32_t clock_request_ = 0;
  volatile int contrast_request_ = -1;
  volatile uint32_t frames_sent_ = 0, last_send_us_ = 0;
};

}  // namespace arclet::drivers
