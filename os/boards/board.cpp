// Turns the board description into devices: buses from the port, drivers on top.
#include "boards/board.h"

#include "drivers/analog_sticks.h"
#include "drivers/gpio_buttons.h"
#include "drivers/mipi_dcs.h"
#include "drivers/oled_i2c.h"
#include "drivers/pca9555.h"
#include "hal/bus.h"

namespace arclet {

namespace {
Board g_board;

hal::DisplayDevice *makeDisplay(const BoardDesc &d) {
  if (isSpiColor(d.display)) {
    const SpiDisplay &s = d.spi;
    drivers::DcsConfig c = {};
    c.name = d.display == DisplayKind::ILI9341_SPI ? "ILI9341" : d.display == DisplayKind::ST7735_SPI ? "ST7735" : "ST7789";
    c.rst = s.rst;
    c.backlight = s.backlight;
    c.width = s.width;
    c.height = s.height;
    c.swap_xy = s.swap_xy;
    c.mirror_x = s.mirror_x;
    c.mirror_y = s.mirror_y;
    c.invert_colors = s.invert_colors;
    c.bgr = s.bgr;
    c.x_gap = s.x_gap;
    c.y_gap = s.y_gap;
    c.st7735 = d.display == DisplayKind::ST7735_SPI;
    auto *panel = new drivers::MipiDcs(c);
    const hal::SpiPanelPins pins = {s.sclk, s.mosi, s.cs, s.dc, s.hz,
                                    size_t(s.width) * drivers::MipiDcs::kBandRows * 2};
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
}
}  // namespace

Board &boardInit() {
  const BoardDesc &d = boardDesc();
  g_board.display = makeDisplay(d);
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
  return g_board;
}

Board &board() { return g_board; }

}  // namespace arclet
