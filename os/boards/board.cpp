// Turns the board description into devices: buses from the port, drivers on top.
#include "boards/board.h"

#include "drivers/analog_sticks.h"
#include "drivers/ft6336.h"
#include "drivers/gpio_buttons.h"
#include "drivers/mipi_dcs.h"
#include "drivers/oled_i2c.h"
#include "drivers/pca9555.h"
#include "hal/bus.h"
#ifdef ARCLET_STUDIO_QEMU
#include "drivers/qemu_display.h"
#include "drivers/qemu_input.h"
#include "port/esp32/studio_peripherals.h"
#endif

namespace arclet {

#if defined(ARCLET_STUDIO_S3)
const BoardDesc &studioMonoDesc();
const BoardDesc &studioH1Desc();
const BoardDesc &studioKodeckDesc();

const BoardDesc &boardDesc() {
  static const BoardDesc &desc = []() -> const BoardDesc & {
    switch (studio::profile()) {
      case studio::Profile::Mono: return studioMonoDesc();
      case studio::Profile::H1: return studioH1Desc();
      case studio::Profile::Kodeck: return studioKodeckDesc();
    }
    return studioKodeckDesc();
  }();
  return desc;
}
#endif

namespace {
Board g_board;

hal::DisplayDevice *makeDisplay(const BoardDesc &d) {
#if defined(ARCLET_STUDIO_S3)
  if (isSpiColor(d.display)) {
    static drivers::QemuDisplay display(d.spi.width, d.spi.height);
    return display.begin() ? &display : nullptr;
  }
  static drivers::QemuOledBus bus(d.i2c.addr, d.i2c.hz);
  auto *oled = new drivers::OledI2c(&bus, d.i2c.addr, true);
  if (oled->begin()) return oled;
  delete oled;
  return nullptr;
#elif defined(ARCLET_STUDIO_BREADBOARD_MONO)
  static drivers::QemuOledBus bus(d.i2c.addr, d.i2c.hz);
  auto *oled = new drivers::OledI2c(&bus, d.i2c.addr, true);
  if (oled->begin()) return oled;
  delete oled;
  return nullptr;
#elif defined(ARCLET_STUDIO_QEMU)
#if defined(ARCLET_BOARD_H1_S3_R1) || defined(ARCLET_BOARD_KODECK_V05)
  static drivers::QemuDisplay display(d.spi.width, d.spi.height);
#elif defined(ARCLET_STUDIO_BREADBOARD_COLOR)
  static drivers::QemuDisplay display(hal::kMonoW, hal::kMonoH);
#else
  static drivers::QemuDisplay display(160, 120);
#endif
  return display.begin() ? &display : nullptr;
#else
  if (isSpiColor(d.display)) {
    const SpiDisplay &s = d.spi;
    drivers::DcsConfig c = {};
    c.name = d.display == DisplayKind::ILI9341_SPI ? "ILI9341" : d.display == DisplayKind::ST7735_SPI ? "ST7735" : "ST7789";
    c.rst = s.rst;
    c.backlight = s.backlight;
    c.backlight_pwm_hz = s.backlight_pwm_hz;
    c.width = s.width;
    c.height = s.height;
    c.swap_xy = s.swap_xy;
    c.mirror_x = s.mirror_x;
    c.mirror_y = s.mirror_y;
    c.flip_frame_y = s.flip_frame_y;
    c.invert_colors = s.invert_colors;
    c.bgr = s.bgr;
    c.x_gap = s.x_gap;
    c.y_gap = s.y_gap;
    c.st7735 = d.display == DisplayKind::ST7735_SPI;
    c.ili9341 = d.display == DisplayKind::ILI9341_SPI;
    c.scan_sync = s.scan_sync;
    auto *panel = new drivers::MipiDcs(c);
    const hal::SpiPanelPins pins = {s.sclk, s.mosi, s.cs, s.dc, s.hz,
                                    drivers::MipiDcs::bufferBytes(c), s.sd_miso, s.sd_cs};
    if (panel->begin(hal::spiPanelOpen(pins, drivers::MipiDcs::onDmaDone, panel))) return panel;
    delete panel;
    return nullptr;
  }
  const I2cDisplay &i = d.i2c;
  if (i.power_pin >= 0) {  // switched supply rail (Heltec Vext)
    hal::gpioOutput(i.power_pin, i.power_on_level);
    hal::delayMs(50);
  }
  if (i.rst >= 0) {
    hal::gpioOutput(i.rst, false);
    hal::delayMs(10);
    hal::gpioWrite(i.rst, true);
    hal::delayMs(10);
  }
  auto *oled = new drivers::OledI2c(hal::i2cOpen(0, i.sda, i.scl, i.hz), i.addr, d.display == DisplayKind::SH1106_I2C);
  if (oled->begin()) return oled;
  delete oled;
  return nullptr;
#endif
}
}  // namespace

Board &boardInit() {
  const BoardDesc &d = boardDesc();
  g_board.display = makeDisplay(d);
#ifdef ARCLET_STUDIO_QEMU
  g_board.inputs[g_board.input_count++] = &drivers::qemuInput();
#else
  if (d.button_count) g_board.inputs[g_board.input_count++] = new drivers::GpioButtons(d.buttons, d.button_count);
  if (d.expander.addr) {
    const I2cExpander &e = d.expander;
    // Port 0 belongs to an I2C display; an expander on other pins gets its own port.
    const bool shared = !isSpiColor(d.display) && e.sda == d.i2c.sda && e.scl == d.i2c.scl;
    auto *x = new drivers::Pca9555(hal::i2cOpen(shared ? 0 : 1, e.sda, e.scl, e.hz), e);
    if (x->begin()) g_board.inputs[g_board.input_count++] = x;
    else hal::log("[input] I2C expander at 0x%02x not answering\n", e.addr);
  }
  if (d.sticks.count) g_board.inputs[g_board.input_count++] = new drivers::AnalogSticks(d.sticks);
#if ARCLET_TOUCH
  if (d.touch.addr && g_board.display) {
    const TouchPanel &t = d.touch;
    auto *touch = new drivers::Ft6336(hal::i2cOpen(0, t.sda, t.scl, t.hz), t, g_board.display->width(),
                                      g_board.display->height());
    if (touch->begin()) g_board.touch = touch;
    else hal::log("[input] touch panel at 0x%02x not answering\n", t.addr);
  }
#endif
#endif
  return g_board;
}

Board &board() { return g_board; }

}  // namespace arclet
