// SPI colour panels that speak MIPI DCS: ST7789, ILI9341, ST7735 (one driver).
// A task on the system core converts frames band by band (palette -> RGB565,
// integer scale) into two DMA buffers; bands that did not change are not sent.
// Portable: only hal/ is used.
#pragma once
#include "hal/bus.h"
#include "hal/devices.h"
#include "hal/hal.h"

namespace arclet::drivers {

struct DcsConfig {
  const char *name;   // "ST7789", ...
  int8_t rst, backlight;
  uint16_t width, height;
  bool swap_xy, mirror_x, mirror_y, invert_colors, bgr;
  uint8_t x_gap, y_gap;
  bool st7735;        // 16 bpp is COLMOD 0x05 there
  uint32_t backlight_pwm_hz;
  bool flip_frame_y = false;
  bool ili9341 = false;  // needs its own power, VCOM, frame rate and gamma values
};

class MipiDcs : public hal::DisplayDevice {
 public:
  static constexpr int kBandRows = 4;
  explicit MipiDcs(const DcsConfig &c) : cfg_(c) {}
  // The bus must be opened with on_done = MipiDcs::onDmaDone and arg = this.
  bool begin(hal::SpiPanelBus *bus);
  static void onDmaDone(void *self);

  const char *name() const override { return cfg_.name; }
  bool color() const override { return true; }
  int width() const override { return cfg_.width; }
  int height() const override { return cfg_.height; }
  void presentMono(const uint8_t *frame) override;
  void presentFrame(const engine::FrameRef &f) override;
  void waitFrame() override;
  void setTheme(uint16_t fg, uint16_t bg) override;
  void setBrightness(uint8_t level) override;

 private:
  struct Job {
    bool mono;
    uint8_t mono_frame[hal::kMonoBytes];
    engine::FrameRef frame;
  };
  static constexpr int kMaxBands = 128;
  static void taskEntry(void *self);
  void loop();
  void render(const Job &j);
  void submit(const Job &j);
  bool cmd(uint8_t c, const uint8_t *d = nullptr, size_t n = 0) { return bus_->command(c, d, n); }
  bool sendRows(int y, int rows, const void *px, size_t bytes);
  void initPanel();
  void applyBacklight();

  DcsConfig cfg_;
  hal::SpiPanelBus *bus_ = nullptr;
  uint16_t *line_[2] = {nullptr, nullptr};
  hal::Sem *dma_free_ = nullptr, *slot_free_ = nullptr, *ready_ = nullptr;
  hal::Task *task_ = nullptr;
  uint16_t fg_ = 0xFFFF, bg_ = 0x0000, border_ = 0x0000;
  Job work_;
  uint32_t band_hash_[kMaxBands];
  bool hash_valid_ = false;
  bool panel_on_ = false, backlight_pwm_ = false;
  // FIFO completion makes the next unused slot the oldest when both are
  // busy. Keep the cursor across frames: an odd final band may still be live.
  uint8_t next_line_ = 0;
  int next_row_ = -1;  // where the panel's write pointer stands, -1 = unknown
  uint32_t busy_us_ = 0, idle_us_ = 0;  // of the frame being rendered
  uint8_t brightness_ = 255;
};

}  // namespace arclet::drivers
