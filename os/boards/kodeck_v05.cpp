// Kodeck v0.5 and its ESP32-S3 test bench:
// https://github.com/kodeckproject/kodeck-library/blob/main/src/KodeckConfig.h
#include "boards/board.h"

#if defined(ARCLET_BOARD_KODECK_V05)

namespace arclet {

static const ButtonPin kButtons[] = {
  {BTN_A, 17}, {BTN_B, 18}, {BTN_X, 0}, {BTN_Y, 47}, {BTN_L1, 42}, {BTN_R1, 16},
};

static const BoardDesc kBoard = {
  .id = "kodeck-v05",
  .name = "Kodeck v0.5",
  .display = DisplayKind::ILI9341_SPI,
  .i2c = {},
  .spi = {.sclk = 12, .mosi = 11, .cs = 10, .dc = 13, .rst = 14, .backlight = 21,
          .width = 320, .height = 240, .hz = 40000000,
          // With MV set, MY controls the horizontal direction in landscape.
          .swap_xy = true, .mirror_x = true, .mirror_y = true, .invert_colors = true,
          .x_gap = 0, .y_gap = 0, .bgr = false, .sd_miso = 41, .sd_cs = 39, .backlight_pwm_hz = 20000, .flip_frame_y = true},
  .buttons = kButtons,
  .button_count = sizeof(kButtons) / sizeof(kButtons[0]),
  .home_combo = BTN_L1 | BTN_R1,
  .home_combo_ms = 1500,
  .audio = {hal::AudioKind::I2S, 7, 9, 6, 15},
  .expander = {},
  .sticks = {.count = 1, .lx = 4, .ly = 5, .rx = -1, .ry = -1, .invert_y = true,
             .left_as_dpad = true, .initial_span = 300},
};

const BoardDesc &boardDesc() { return kBoard; }

}  // namespace arclet

#endif
