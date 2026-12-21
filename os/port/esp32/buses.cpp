// HAL buses on ESP-IDF: GPIO, ADC (oneshot), I2C (i2c_master), SPI panel link (esp_lcd panel IO).
#include <freertos/FreeRTOS.h>
#include <driver/gpio.h>
#include <esp_attr.h>
#include <driver/i2c_master.h>
#include <driver/ledc.h>
#include <driver/spi_master.h>
#include <esp_adc/adc_cali_scheme.h>
#include <esp_adc/adc_oneshot.h>
#include <esp_lcd_panel_io.h>
#if defined(ARCLET_BOARD_KODECK_V05) && !defined(ARCLET_STUDIO_QEMU)
#include <esp_rom_sys.h>
#include <soc/gpio_reg.h>
#include <soc/gpio_sig_map.h>
#include <soc/soc.h>
#define ARCLET_PANEL_READ 1
#endif

#include <map>
#include <mutex>

#include "hal/bus.h"
#include "port/esp32/sd_card.h"

namespace arclet::hal {

void gpioInput(int pin, bool pullup) {
  gpio_config_t c = {};
  c.pin_bit_mask = 1ULL << pin;
  c.mode = GPIO_MODE_INPUT;
  c.pull_up_en = pullup ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE;
  gpio_config(&c);
}
void gpioOutput(int pin, bool level) {
  gpio_set_level(gpio_num_t(pin), level);
  gpio_config_t c = {};
  c.pin_bit_mask = 1ULL << pin;
  c.mode = GPIO_MODE_INPUT_OUTPUT;  // readable back, as before
  gpio_config(&c);
  gpio_set_level(gpio_num_t(pin), level);
}
bool gpioRead(int pin) { return gpio_get_level(gpio_num_t(pin)) != 0; }
void gpioWrite(int pin, bool level) { gpio_set_level(gpio_num_t(pin), level); }

// The audio buzzer uses timer 0/channel 0.
bool backlightPwmBegin(int pin, uint32_t hz) {
  ledc_timer_config_t timer = {};
  timer.speed_mode = LEDC_LOW_SPEED_MODE;
  timer.duty_resolution = LEDC_TIMER_8_BIT;
  timer.timer_num = LEDC_TIMER_1;
  timer.freq_hz = hz;
  timer.clk_cfg = LEDC_AUTO_CLK;
  if (ledc_timer_config(&timer) != ESP_OK) return false;

  ledc_channel_config_t channel = {};
  channel.gpio_num = pin;
  channel.speed_mode = LEDC_LOW_SPEED_MODE;
  channel.channel = LEDC_CHANNEL_1;
  channel.timer_sel = LEDC_TIMER_1;
  return ledc_channel_config(&channel) == ESP_OK;
}

void backlightPwmWrite(uint8_t level) {
  const uint32_t duty = level == 255 ? 256 : level;
  // ledc_set_duty_and_update() is part of the fade service (ledc_fade_func_install) and
  // does nothing without it: set and latch the duty directly.
  ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1, duty);
  ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1);
}

namespace {
// 12-bit reading, full range (12 dB attenuation), as the sticks and battery divider expect.
int readAdc(int pin, adc_unit_t &unit, adc_channel_t &ch) {
  static adc_oneshot_unit_handle_t units[2] = {};
  static uint64_t configured = 0;
  if (adc_oneshot_io_to_channel(pin, &unit, &ch) != ESP_OK) return -1;
  adc_oneshot_unit_handle_t &u = units[unit == ADC_UNIT_1 ? 0 : 1];
  if (!u) {
    adc_oneshot_unit_init_cfg_t uc = {};
    uc.unit_id = unit;
    if (adc_oneshot_new_unit(&uc, &u) != ESP_OK) return -1;
  }
  if (!(configured & (1ULL << pin))) {
    adc_oneshot_chan_cfg_t cc = {};
    cc.atten = ADC_ATTEN_DB_12;
    cc.bitwidth = ADC_BITWIDTH_12;
    if (adc_oneshot_config_channel(u, ch, &cc) != ESP_OK) return -1;
    configured |= 1ULL << pin;
  }
  int v = 0;
  return adc_oneshot_read(u, ch, &v) == ESP_OK ? v : -1;  // ADC2 is busy while Wi-Fi runs (ESP32)
}
}  // namespace

int adcRead(int pin) {
  adc_unit_t unit;
  adc_channel_t channel;
  return readAdc(pin, unit, channel);
}

#if defined(ARCLET_BOARD_KODECK_V05) && !defined(ARCLET_STUDIO_QEMU)
int adcReadMillivolts(int pin) {
  static adc_cali_handle_t calibration[SOC_ADC_CHANNEL_NUM(0)] = {};
  adc_unit_t unit;
  adc_channel_t channel;
  const int raw = readAdc(pin, unit, channel);
  if (raw < 0 || unit != ADC_UNIT_1) return -1;
  auto &handle = calibration[channel];
  if (!handle) {
    adc_cali_curve_fitting_config_t config{};
    config.unit_id = unit;
    config.chan = channel;
    config.atten = ADC_ATTEN_DB_12;
    config.bitwidth = ADC_BITWIDTH_12;
    if (adc_cali_create_scheme_curve_fitting(&config, &handle) != ESP_OK) return -1;
  }
  int mv;
  return adc_cali_raw_to_voltage(handle, raw, &mv) == ESP_OK ? mv : -1;
}
#endif

namespace {
class MasterBus : public I2cBus {
 public:
  i2c_master_bus_handle_t bus = nullptr;
  uint32_t hz = 400000;
  // Serialise transfers from the display task and the input sampler.
  bool probe(uint8_t addr) override {
    std::lock_guard<std::mutex> l(m_);
    return i2c_master_probe(bus, addr, kTimeoutMs) == ESP_OK;
  }
  bool write(uint8_t addr, const uint8_t *prefix, size_t plen, const uint8_t *data, size_t len) override {
    std::lock_guard<std::mutex> l(m_);
    i2c_master_dev_handle_t d = dev(addr);
    if (!d) return false;
    i2c_master_transmit_multi_buffer_info_t parts[2];
    size_t n = 0;
    if (plen) parts[n++] = {const_cast<uint8_t *>(prefix), plen};
    if (len) parts[n++] = {const_cast<uint8_t *>(data), len};
    return n && i2c_master_multi_buffer_transmit(d, parts, n, kTimeoutMs) == ESP_OK;
  }
  void setClock(uint32_t new_hz) override {
    std::lock_guard<std::mutex> l(m_);
    if (new_hz == hz) return;
    hz = new_hz;
    for (auto &x : devs_) i2c_master_bus_rm_device(x.second);
    devs_.clear();
  }
  bool read(uint8_t addr, uint8_t reg, uint8_t *buf, size_t len) override {
    std::lock_guard<std::mutex> l(m_);
    i2c_master_dev_handle_t d = dev(addr);
    return d && i2c_master_transmit_receive(d, &reg, 1, buf, len, kTimeoutMs) == ESP_OK;
  }

 private:
  static constexpr int kTimeoutMs = 50;
  std::mutex m_;
  std::map<uint8_t, i2c_master_dev_handle_t> devs_;
  i2c_master_dev_handle_t dev(uint8_t addr) {
    auto it = devs_.find(addr);
    if (it != devs_.end()) return it->second;
    i2c_device_config_t c = {};
    c.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    c.device_address = addr;
    c.scl_speed_hz = hz;
    i2c_master_dev_handle_t d = nullptr;
    if (i2c_master_bus_add_device(bus, &c, &d) != ESP_OK) return nullptr;
    devs_[addr] = d;
    return d;
  }
};

class LcdIoBus : public SpiPanelBus {
 public:
  esp_lcd_panel_io_handle_t io = nullptr;
  DoneFn done = nullptr;
  void *arg = nullptr;
  bool command(uint8_t cmd, const uint8_t *data, size_t len) override {
    return esp_lcd_panel_io_tx_param(io, cmd, data, len) == ESP_OK;
  }
  bool pixels(uint8_t cmd, const void *px, size_t bytes) override {
    return esp_lcd_panel_io_tx_color(io, cmd, px, bytes) == ESP_OK;
  }
#ifdef ARCLET_PANEL_READ
  // Reads need a slower clock than the panel link has, so they go through a second device
  // on the bus. It has no chip select of its own: the pin is lent to it while it owns the bus.
  spi_device_handle_t reader = nullptr;
  int cs = -1, dc = -1;
  bool openReader() {
    spi_device_interface_config_t c = {};
    c.clock_speed_hz = 5000000;
    c.mode = 0;
    c.spics_io_num = -1;
    c.queue_size = 1;
    return spi_bus_add_device(SPI2_HOST, &c, &reader) == ESP_OK;
  }
  int scanLine() override {
    if (!reader || spi_device_acquire_bus(reader, portMAX_DELAY) != ESP_OK) return -1;
    const uint32_t route = GPIO_FUNC0_OUT_SEL_CFG_REG + 4 * cs, routed = REG_READ(route);
    gpio_set_level(gpio_num_t(cs), 1);
    REG_WRITE(route, SIG_GPIO_OUT_IDX | GPIO_FUNC0_OEN_SEL);
    gpio_set_level(gpio_num_t(dc), 0);
    gpio_set_level(gpio_num_t(cs), 0);
    spi_transaction_t ask = {};
    ask.flags = SPI_TRANS_USE_TXDATA;
    ask.length = 8;
    ask.tx_data[0] = 0x45;  // Get_Scanline
    bool ok = spi_device_polling_transmit(reader, &ask) == ESP_OK;
    esp_rom_delay_us(3);
    gpio_set_level(gpio_num_t(dc), 1);
    spi_transaction_t answer = {};
    answer.flags = SPI_TRANS_USE_TXDATA | SPI_TRANS_USE_RXDATA;
    answer.length = 24;
    ok = ok && spi_device_polling_transmit(reader, &answer) == ESP_OK;
    gpio_set_level(gpio_num_t(cs), 1);
    REG_WRITE(route, routed);
    spi_device_release_bus(reader);
    if (!ok) return -1;
    // One dummy clock, then 16 bits with the line in the low ones.
    const uint32_t bits = uint32_t(answer.rx_data[0]) << 16 | uint32_t(answer.rx_data[1]) << 8 | answer.rx_data[2];
    return int(bits >> 7 & 0xFFFF);
  }
#endif
};

bool IRAM_ATTR onTransDone(esp_lcd_panel_io_handle_t, esp_lcd_panel_io_event_data_t *, void *ctx) {
  auto *b = static_cast<LcdIoBus *>(ctx);
  if (b->done) b->done(b->arg);
  return false;  // the callee yields from its ISR give if needed
}
}  // namespace

I2cBus *i2cOpen(int port, int sda, int scl, uint32_t hz) {
  static MasterBus *open[2] = {};  // a bus shared by two devices is opened once
  if (port < 0 || port > 1) return nullptr;
  if (open[port]) return open[port];
  i2c_master_bus_config_t c = {};
  c.i2c_port = i2c_port_num_t(port);
  c.sda_io_num = gpio_num_t(sda);
  c.scl_io_num = gpio_num_t(scl);
  c.clk_source = I2C_CLK_SRC_DEFAULT;
  c.glitch_ignore_cnt = 7;
  c.flags.enable_internal_pullup = true;
  auto *b = new MasterBus();
  if (i2c_new_master_bus(&c, &b->bus) != ESP_OK) {
    delete b;
    return nullptr;
  }
  b->hz = hz;
  open[port] = b;
  return b;
}

SpiPanelBus *spiPanelOpen(const SpiPanelPins &p, DoneFn on_done, void *arg) {
  spi_bus_config_t bus = {};
  bus.sclk_io_num = p.sclk;
  bus.mosi_io_num = p.mosi;
  bus.miso_io_num = p.sd_miso;
  bus.quadwp_io_num = -1;
  bus.quadhd_io_num = -1;
  bus.max_transfer_sz = int(p.max_transfer);
  // Put the SD card in SPI mode before the LCD drives the bus. Until then an
  // inserted card can respond to clocks even when its chip select is high.
  if (p.sd_cs >= 0) {
    gpioOutput(p.cs, true);
    gpioOutput(p.sd_cs, true);
  }
  if (spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO) != ESP_OK) return nullptr;
  const bool cardAttached = p.sd_cs >= 0 && attachSpiCard(SPI2_HOST, p.sd_cs);
  if (p.sd_cs >= 0 && !cardAttached) gpioOutput(p.sd_cs, true);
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
    if (!cardAttached) spi_bus_free(SPI2_HOST);
    delete b;
    return nullptr;
  }
#ifdef ARCLET_PANEL_READ
  b->cs = p.cs;
  b->dc = p.dc;
  if (p.sd_miso < 0 || !b->openReader()) b->reader = nullptr;
#endif
  return b;
}

}  // namespace arclet::hal
