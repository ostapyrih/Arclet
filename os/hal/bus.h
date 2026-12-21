// Buses the drivers are written against. A driver for an SSD1306 or an ST7789
// never touches chip registers: it gets one of these from the port.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace arclet::hal {

void gpioInput(int pin, bool pullup);
void gpioOutput(int pin, bool level);
bool gpioRead(int pin);
void gpioWrite(int pin, bool level);
bool backlightPwmBegin(int pin, uint32_t hz);  // starts at zero duty
void backlightPwmWrite(uint8_t level);  // 0 = off, 255 = full duty
int adcRead(int pin);  // raw 12-bit reading of an analog pin (0..4095), -1 = not an ADC pin

class I2cBus {
 public:
  virtual ~I2cBus() = default;
  virtual bool probe(uint8_t addr) = 0;
  // One transaction: prefix bytes then data bytes (e.g. a control byte + payload).
  virtual bool write(uint8_t addr, const uint8_t *prefix, size_t prefix_len, const uint8_t *data, size_t len) = 0;
  virtual void setClock(uint32_t hz) = 0;
  // Writes `reg`, then reads len bytes (repeated start).
  virtual bool read(uint8_t addr, uint8_t reg, uint8_t *buf, size_t len) = 0;
};
I2cBus *i2cOpen(int port, int sda, int scl, uint32_t hz);

// SPI link to a MIPI DCS panel (command/data line, DMA for pixels).
struct SpiPanelPins {
  int8_t sclk, mosi, cs, dc;
  uint32_t hz;
  size_t max_transfer;  // largest pixel transfer in bytes
  int8_t sd_miso, sd_cs;  // -1 when no microSD shares the bus
};
class SpiPanelBus {
 public:
  virtual ~SpiPanelBus() = default;
  virtual bool command(uint8_t cmd, const uint8_t *data, size_t len) = 0;  // blocking
  // Queues pixels by DMA; `px` must stay valid until on_done (given at open) fires.
  // Accepted transfers complete exactly once in FIFO order. On false the
  // caller still owns the buffer and no callback will follow.
  virtual bool pixels(uint8_t cmd, const void *px, size_t bytes) = 0;
  // The line the panel is refreshing now; -1 = this board cannot read from the panel.
  virtual int scanLine() { return -1; }
};
using DoneFn = void (*)(void *arg);  // called from an ISR
SpiPanelBus *spiPanelOpen(const SpiPanelPins &pins, DoneFn on_done, void *arg);

}  // namespace arclet::hal
