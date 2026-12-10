// HAL buses on ESP-IDF: GPIO (Arduino), I2C (Wire), SPI panel link (esp_lcd panel IO).
#include <Arduino.h>
#include <Wire.h>
#include <driver/spi_master.h>
#include <esp_lcd_panel_io.h>

#include "hal/bus.h"

namespace arclet::hal {

void gpioInput(int pin, bool pullup) { pinMode(pin, pullup ? INPUT_PULLUP : INPUT); }
void gpioOutput(int pin, bool level) {
  pinMode(pin, OUTPUT);
  digitalWrite(pin, level ? HIGH : LOW);
}
bool gpioRead(int pin) { return digitalRead(pin) == HIGH; }
int adcRead(int pin) {
  const int v = analogRead(pin);
  return v < 0 ? -1 : v;
}
void gpioWrite(int pin, bool level) { digitalWrite(pin, level ? HIGH : LOW); }

namespace {
class WireBus : public I2cBus {
 public:
  explicit WireBus(TwoWire &w) : w_(w) {}
  bool probe(uint8_t addr) override {
    w_.beginTransmission(addr);
    return w_.endTransmission() == 0;
  }
  bool write(uint8_t addr, const uint8_t *prefix, size_t plen, const uint8_t *data, size_t len) override {
    w_.beginTransmission(addr);
    if (plen) w_.write(prefix, plen);
    if (len) w_.write(data, len);
    return w_.endTransmission() == 0;
  }
  void setClock(uint32_t hz) override { w_.setClock(hz); }
  bool read(uint8_t addr, uint8_t reg, uint8_t *buf, size_t len) override {
    w_.beginTransmission(addr);
    w_.write(reg);
    if (w_.endTransmission(false) != 0) return false;
    if (w_.requestFrom(addr, uint8_t(len)) != len) return false;
    for (size_t i = 0; i < len; i++) buf[i] = uint8_t(w_.read());
    return true;
  }

 private:
  TwoWire &w_;
};

class LcdIoBus : public SpiPanelBus {
 public:
  esp_lcd_panel_io_handle_t io = nullptr;
  DoneFn done = nullptr;
  void *arg = nullptr;
  void command(uint8_t cmd, const uint8_t *data, size_t len) override { esp_lcd_panel_io_tx_param(io, cmd, data, len); }
  void pixels(uint8_t cmd, const void *px, size_t bytes) override { esp_lcd_panel_io_tx_color(io, cmd, px, bytes); }
};

bool IRAM_ATTR onTransDone(esp_lcd_panel_io_handle_t, esp_lcd_panel_io_event_data_t *, void *ctx) {
  auto *b = static_cast<LcdIoBus *>(ctx);
  if (b->done) b->done(b->arg);
  return false;  // the callee yields from its ISR give if needed
}
}  // namespace

I2cBus *i2cOpen(int port, int sda, int scl, uint32_t hz) {
  TwoWire &w = port == 0 ? Wire : Wire1;
  w.begin(sda, scl, hz);
  return new WireBus(w);
}

SpiPanelBus *spiPanelOpen(const SpiPanelPins &p, DoneFn on_done, void *arg) {
  spi_bus_config_t bus = {};
  bus.sclk_io_num = p.sclk;
  bus.mosi_io_num = p.mosi;
  bus.miso_io_num = -1;
  bus.quadwp_io_num = -1;
  bus.quadhd_io_num = -1;
  bus.max_transfer_sz = int(p.max_transfer);
  if (spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO) != ESP_OK) return nullptr;
  auto *b = new LcdIoBus();
  b->done = on_done;
  b->arg = arg;
  esp_lcd_panel_io_spi_config_t cfg = {};
  cfg.dc_gpio_num = gpio_num_t(p.dc);
  cfg.cs_gpio_num = gpio_num_t(p.cs);
  cfg.pclk_hz = p.hz;
  cfg.lcd_cmd_bits = 8;
  cfg.lcd_param_bits = 8;
  cfg.spi_mode = 0;
  cfg.trans_queue_depth = 2;
  cfg.on_color_trans_done = onTransDone;
  cfg.user_ctx = b;
  if (esp_lcd_new_panel_io_spi(SPI2_HOST, &cfg, &b->io) != ESP_OK) {
    delete b;
    return nullptr;
  }
  return b;
}

}  // namespace arclet::hal
