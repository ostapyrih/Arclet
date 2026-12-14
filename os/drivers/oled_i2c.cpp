#include "drivers/oled_i2c.h"
#include "kernel/diagnostics.h"

#include <string.h>

namespace arclet::drivers {

namespace {
constexpr int kChunk = 64;  // data bytes per I2C transaction
}

void OledI2c::command(const uint8_t *cmds, size_t n) {
  const uint8_t ctrl = 0x00;
  bus_->write(addr_, &ctrl, 1, cmds, n);
}

// Sends only the 64-byte chunks that changed since the last frame (spec 2.6).
void OledI2c::sendFrame(const uint8_t *fb) {
  const uint8_t col_offset = sh1106_ ? 2 : 0;  // SH1106 RAM is 132 columns wide
  const uint8_t data_ctrl = 0x40;
  for (int page = 0; page < hal::kMonoH / 8; page++) {
    const uint8_t *row = fb + page * hal::kMonoW;
    for (int x = 0; x < hal::kMonoW; x += kChunk) {
      const int off = page * hal::kMonoW + x;
      if (shown_valid_ && memcmp(shown_ + off, row + x, kChunk) == 0) continue;
      const uint8_t col = uint8_t(col_offset + x);
      const uint8_t addr[] = {uint8_t(0xB0 | page), uint8_t(col & 0x0F), uint8_t(0x10 | (col >> 4))};
      command(addr, sizeof(addr));
      bus_->write(addr_, &data_ctrl, 1, row + x, kChunk);
      memcpy(shown_ + off, row + x, kChunk);
    }
  }
  shown_valid_ = true;
}

void OledI2c::init() {
  const uint8_t common[] = {
      0xAE,        // display off
      0xD5, 0x80,  // clock divide
      0xA8, 0x3F,  // multiplex 64
      0xD3, 0x00,  // display offset
      0x40,        // start line 0
      0xA1,        // segment remap
      0xC8,        // COM scan descending
      0xDA, 0x12,  // COM pins
      0x81, 0xCF,  // contrast
      0xD9, 0xF1,  // pre-charge
      0xDB, 0x40,  // VCOM detect
      0xA4,        // resume to RAM content
      0xA6,        // normal (not inverted)
  };
  command(common, sizeof(common));
  if (sh1106_) {
    const uint8_t pump[] = {0xAD, 0x8B};  // DC-DC on
    command(pump, sizeof(pump));
  } else {
    const uint8_t pump[] = {0x8D, 0x14, 0x20, 0x02};  // charge pump on, page addressing
    command(pump, sizeof(pump));
  }
}

bool OledI2c::begin() {
  // Right after flashing (or power-up through a switched rail) the panel can miss
  // the first probe: retry for ~0.5 s.
  bool found = false;
  for (int attempt = 0; attempt < 10 && !found; attempt++) {
    found = bus_->probe(addr_);
    if (!found) hal::delayMs(50);
  }
  if (!found) return false;
  init();
  slot_free_ = hal::semBinary(true);
  ready_ = hal::semBinary(false);
  task_ = hal::taskSpawn("display", taskEntry, this, 3072, hal::kPrioDisplay, hal::kCoreGame);
  return task_ != nullptr;
}

void OledI2c::taskEntry(void *self) { static_cast<OledI2c *>(self)->loop(); }

void OledI2c::loop() {
  bool panel_on = false;
  for (;;) {
    hal::semTake(ready_, hal::kForever);
    memcpy(sending_, pending_, hal::kMonoBytes);
    queued_ = false;
    hal::semGive(slot_free_);  // the game may submit the next frame now
    if (clock_request_) {
      bus_->setClock(clock_request_);
      clock_request_ = 0;
      shown_valid_ = false;
    }
    if (contrast_request_ >= 0) {
      const uint8_t c[] = {0x81, uint8_t(contrast_request_)};
      command(c, 2);
      contrast_request_ = -1;
    }
    const bool profile = diagnostics::profiling();
    const uint32_t t0 = profile ? hal::micros() : 0;
    sendFrame(sending_);
    // Pixels in display RAM are undefined until the first complete frame.
    if (!panel_on) {
      const uint8_t on = 0xAF;
      command(&on, 1);
      panel_on = true;
    }
    if (profile && diagnostics::profiling()) diagnostics::frameRendered(t0);
    if (diagnostics::beginCapture(128, 64, "mono-pages")) {
      diagnostics::captureBytes(sending_, sizeof sending_);
      diagnostics::endCapture();
    }
  }
}

void OledI2c::presentMono(const uint8_t *frame) {
  if (!task_) return;
  hal::semTake(slot_free_, hal::kForever);
  hal::TaskSwitchGuard guard;
  memcpy(pending_, frame, hal::kMonoBytes);
  queued_ = true;
  hal::semGive(ready_);
}

void OledI2c::recoverAfterKill() {
  if (task_ && !queued_) hal::semGive(slot_free_);  // no-op if it is already free
}

void OledI2c::setBrightness(uint8_t level) { contrast_request_ = level; }

}  // namespace arclet::drivers
