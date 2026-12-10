#include "display/color_display.h"

#include <Arduino.h>
#include <driver/gpio.h>
#include <driver/spi_master.h>
#include <esp_lcd_panel_io.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <string.h>

namespace arclet::display::color {

namespace {
constexpr int kBandRows = 4;  // rows per DMA transfer (2 buffers of w*4*2 bytes = 5 KB at 320 px)
constexpr int kMaxBands = 128;

const HardwareProfile *g_hw = nullptr;
esp_lcd_panel_io_handle_t g_io = nullptr;
int g_w = 0, g_h = 0;
uint16_t *g_line[2] = {nullptr, nullptr};
SemaphoreHandle_t g_dma_done = nullptr;  // counting: free line buffers
SemaphoreHandle_t g_slot_free = nullptr;
TaskHandle_t g_task = nullptr;
uint16_t g_fg = 0xFFFF, g_bg = 0x0000, g_border = 0x0000;

// The job the task works on: either a mono frame (copied) or a canvas frame (by reference).
struct Job {
  bool mono;
  uint8_t mono_frame[1024];
  engine::FrameRef frame;
};
Job g_pending, g_work;
uint32_t g_band_hash[kMaxBands];
bool g_hash_valid = false;

bool IRAM_ATTR onTransDone(esp_lcd_panel_io_handle_t, esp_lcd_panel_io_event_data_t *, void *) {
  BaseType_t woken = pdFALSE;
  xSemaphoreGiveFromISR(g_dma_done, &woken);
  return woken == pdTRUE;
}

// Plain MIPI DCS, understood by ST7789, ILI9341 and ST7735 alike: no panel-specific driver.
enum : uint8_t { SWRESET = 0x01, SLPOUT = 0x11, INVOFF = 0x20, INVON = 0x21, DISPON = 0x29,
                 CASET = 0x2A, RASET = 0x2B, RAMWR = 0x2C, MADCTL = 0x36, COLMOD = 0x3A };

void cmd(uint8_t c, const uint8_t *data = nullptr, size_t n = 0) { esp_lcd_panel_io_tx_param(g_io, c, data, n); }

// Window + pixels. The pixels go by DMA; onTransDone frees the buffer.
void sendRect(int x, int y, int w, int h, const void *px, size_t bytes) {
  const int x0 = x + g_hw->spi.x_gap, x1 = x0 + w - 1, y0 = y + g_hw->spi.y_gap, y1 = y0 + h - 1;
  const uint8_t ca[] = {uint8_t(x0 >> 8), uint8_t(x0), uint8_t(x1 >> 8), uint8_t(x1)};
  const uint8_t ra[] = {uint8_t(y0 >> 8), uint8_t(y0), uint8_t(y1 >> 8), uint8_t(y1)};
  cmd(CASET, ca, 4);
  cmd(RASET, ra, 4);
  esp_lcd_panel_io_tx_color(g_io, RAMWR, px, bytes);
}

void initPanel(const HardwareProfile &hw) {
  const SpiDisplay &d = hw.spi;
  if (d.rst >= 0) {
    pinMode(d.rst, OUTPUT);
    digitalWrite(d.rst, LOW);
    delay(10);
    digitalWrite(d.rst, HIGH);
  } else {
    cmd(SWRESET);
  }
  delay(120);
  cmd(SLPOUT);
  delay(120);
  const uint8_t colmod = hw.display == DisplayKind::ST7735_SPI ? 0x05 : 0x55;  // 16 bpp RGB565
  cmd(COLMOD, &colmod, 1);
  const uint8_t madctl = uint8_t((d.mirror_y ? 0x80 : 0) | (d.mirror_x ? 0x40 : 0) | (d.swap_xy ? 0x20 : 0) |
                                 (d.bgr ? 0x08 : 0));
  cmd(MADCTL, &madctl, 1);
  cmd(d.invert_colors ? INVON : INVOFF);
  cmd(DISPON);
  delay(20);
}

const char *panelName(DisplayKind k) {
  return k == DisplayKind::ILI9341_SPI ? "ILI9341" : k == DisplayKind::ST7735_SPI ? "ST7735" : "ST7789";
}

uint32_t hashBand(const uint16_t *p, int n) {  // FNV-1a over the band's pixels
  uint32_t h = 2166136261u;
  for (int i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
  return h;
}

void renderJob(const Job &j) {
  const bool same_shape = g_hash_valid;
  int buf = 0;
  for (int band = 0; band * kBandRows < g_h; band++) {
    const int y0 = band * kBandRows, rows = (g_h - y0) < kBandRows ? g_h - y0 : kBandRows;
    xSemaphoreTake(g_dma_done, portMAX_DELAY);  // a free line buffer
    uint16_t *dst = g_line[buf];
    for (int r = 0; r < rows; r++) {
      uint16_t *row = dst + r * g_w;
      if (j.mono) {
        const int s = engine::fitScale(128, 64, g_w, g_h);
        engine::monoRowRgb565(j.mono_frame, y0 + r, g_w, g_h, s, g_fg, g_bg, g_border, row);
      } else {
        const int s = engine::fitScale(j.frame.w, j.frame.h, g_w, g_h);
        engine::frameRowRgb565(j.frame, y0 + r, g_w, g_h, s, g_border, row);
      }
      // the panel wants big-endian RGB565
      for (int x = 0; x < g_w; x++) row[x] = uint16_t((row[x] >> 8) | (row[x] << 8));
    }
    const uint32_t h = hashBand(dst, rows * g_w);
    if (same_shape && band < kMaxBands && g_band_hash[band] == h) {
      xSemaphoreGive(g_dma_done);  // unchanged: nothing to send, buffer is free again
      continue;
    }
    if (band < kMaxBands) g_band_hash[band] = h;
    sendRect(0, y0, g_w, rows, dst, rows * g_w * 2);
    buf ^= 1;
  }
  g_hash_valid = true;
}

void displayTask(void *) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    renderJob(g_work);
    xSemaphoreGive(g_slot_free);
  }
}

void submit(const Job &j) {
  if (!g_task) return;
  xSemaphoreTake(g_slot_free, portMAX_DELAY);  // the previous frame has been sent
  // Canvas frames are read in place: the engine keeps them until the next present.
  if (j.mono) { g_work.mono = true; memcpy(g_work.mono_frame, j.mono_frame, 1024); }
  else { g_work.mono = false; g_work.frame = j.frame; }
  xTaskNotifyGive(g_task);
}
}  // namespace

bool begin(const HardwareProfile &hw) {
  g_hw = &hw;
  const SpiDisplay &d = hw.spi;
  g_w = d.width;
  g_h = d.height;
  spi_bus_config_t bus = {};
  bus.sclk_io_num = d.sclk;
  bus.mosi_io_num = d.mosi;
  bus.miso_io_num = -1;
  bus.quadwp_io_num = -1;
  bus.quadhd_io_num = -1;
  bus.max_transfer_sz = g_w * kBandRows * 2;
  if (spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO) != ESP_OK) return false;

  g_dma_done = xSemaphoreCreateCounting(2, 2);
  esp_lcd_panel_io_spi_config_t io_cfg = {};
  io_cfg.dc_gpio_num = gpio_num_t(d.dc);
  io_cfg.cs_gpio_num = gpio_num_t(d.cs);
  io_cfg.pclk_hz = d.hz;
  io_cfg.lcd_cmd_bits = 8;
  io_cfg.lcd_param_bits = 8;
  io_cfg.spi_mode = 0;
  io_cfg.trans_queue_depth = 2;
  io_cfg.on_color_trans_done = onTransDone;
  if (esp_lcd_new_panel_io_spi(SPI2_HOST, &io_cfg, &g_io) != ESP_OK) return false;
  initPanel(hw);
  if (d.backlight >= 0) { pinMode(d.backlight, OUTPUT); digitalWrite(d.backlight, HIGH); }

  for (auto &b : g_line) {
    b = static_cast<uint16_t *>(heap_caps_malloc(g_w * kBandRows * 2, MALLOC_CAP_DMA));
    if (!b) return false;
  }
  g_slot_free = xSemaphoreCreateBinary();
  xSemaphoreGive(g_slot_free);
  xTaskCreatePinnedToCore(displayTask, "display", 4096, nullptr, 5, &g_task, 0);
  Serial.printf("[display] %s %dx%d, SPI %u MHz\n", panelName(hw.display), g_w, g_h, unsigned(d.hz / 1000000));
  return true;
}

void presentMono(const uint8_t *frame) {
  static Job j;
  j.mono = true;
  memcpy(j.mono_frame, frame, 1024);
  submit(j);
}

void presentFrame(const engine::FrameRef &f) {
  Job j;
  j.mono = false;
  j.frame = f;
  submit(j);
}

void recoverAfterKill() {
  if (g_slot_free) xSemaphoreGive(g_slot_free);
}

void setTheme(uint16_t fg, uint16_t bg) {
  g_fg = fg;
  g_bg = bg;
  g_hash_valid = false;
}

}  // namespace arclet::display::color
