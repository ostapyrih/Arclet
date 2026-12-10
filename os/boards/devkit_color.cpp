// Reference colour board (spec 3.1): ESP32 DevKit V1 + 2.0-2.4" ST7789 320x240 SPI
// display, 6 buttons, I2S amplifier (MAX98357A). Pins avoid the strapping pins
// where possible. Class "Core". `pio run -e devkit-color`.
#include "boards/board.h"

#if defined(ARCLET_BOARD_DEVKIT_COLOR)

namespace arclet {

static const ButtonPin kButtons[] = {
  {BTN_UP, 32}, {BTN_DOWN, 33}, {BTN_LEFT, 27}, {BTN_RIGHT, 14}, {BTN_A, 13}, {BTN_B, 21},  // to GND, internal pull-ups
};

static const BoardDesc kBoard = {
  .id = "devkit-color",
  .name = "DevKit + ST7789",
  .display = DisplayKind::ST7789_SPI,
  .i2c = {-1, -1, 0, 0, -1, -1, false},
  .spi = {.sclk = 18, .mosi = 23, .cs = 5, .dc = 16, .rst = 17, .backlight = 4, .width = 320, .height = 240,
          .hz = 40000000, .swap_xy = true, .mirror_x = true, .mirror_y = false, .invert_colors = true,
          .x_gap = 0, .y_gap = 0, .bgr = false},
  .buttons = kButtons,
  .button_count = sizeof(kButtons) / sizeof(kButtons[0]),
  .home_combo = BTN_UP | BTN_DOWN | BTN_A | BTN_B,
  .home_combo_ms = 1500,
  .audio = {hal::AudioKind::I2S, 22, 26, 25, -1},
};

const BoardDesc &boardDesc() { return kBoard; }

}  // namespace arclet

#endif
