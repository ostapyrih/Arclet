// Devices the kernel talks to. Drivers implement them on top of hal buses.
#pragma once
#include <stdint.h>

#include "engine/gfx.h"

namespace arclet::hal {

constexpr int kMonoW = 128, kMonoH = 64, kMonoBytes = 1024;  // Arduboy layout: 8 vertical px per byte

class DisplayDevice {
 public:
  virtual ~DisplayDevice() = default;
  virtual const char *name() const = 0;
  virtual bool color() const = 0;
  virtual int width() const = 0;
  virtual int height() const = 0;
  // Hands a frame to the display task; blocks only while the previous one is not picked up.
  virtual void presentMono(const uint8_t *frame) = 0;
  virtual void presentFrame(const engine::FrameRef &f) = 0;  // colour displays; held until the next present
  virtual void waitFrame() {}           // no further access to caller-owned frame data
  virtual void setTheme(uint16_t fg, uint16_t bg) {}  // RGB565 for mono frames on colour panels
  virtual void setBrightness(uint8_t level) {}        // 0..255
  virtual void setBusClock(uint32_t hz) {}
};

// One source of buttons (and axes): GPIO buttons, an I2C expander, a gamepad.
class InputDevice {
 public:
  virtual ~InputDevice() = default;
  virtual const char *name() const = 0;
  virtual uint32_t buttonsAvailable() const = 0;  // ARC_BTN_* bits this device can produce
  virtual uint8_t axesAvailable() const { return 0; }
  virtual bool connected() const { return true; }
  virtual bool debounceInKernel() const { return true; }  // raw contacts: the sampler debounces
  virtual uint32_t read() = 0;                            // buttons down now; called at 1 kHz
  virtual int16_t axis(int i) { return 0; }
};

// A touch panel over the display.
class TouchDevice {
 public:
  virtual ~TouchDevice() = default;
  // True while touched, and once for a tap since the last call. In panel pixels.
  virtual bool read(int16_t *x, int16_t *y) = 0;
};

}  // namespace arclet::hal
