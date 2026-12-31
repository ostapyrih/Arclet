// Kodeck v0.5 circuit board, as kodeck-library a7b585d/f7fdf4f (15.12.2026) describes it:
// https://github.com/kodeckproject/kodeck-library/blob/main/src/KodeckConfig.h
// (the ESP32-S3 test bench has A 17, B 18, Y 47, X 0 and the screen and stick turned by 180°).
#include "boards/board.h"

#if defined(ARCLET_BOARD_KODECK_V05) || defined(ARCLET_STUDIO_S3)

namespace arclet {

static const ButtonPin kButtons[] = {
  {BTN_A, 18}, {BTN_B, 17}, {BTN_X, 47}, {BTN_Y, 0}, {BTN_L1, 42}, {BTN_R1, 16},
};

static const BoardDesc kBoard = {
  .id = "kodeck-v05",
  .name = "Kodeck v0.5",
  .display = DisplayKind::ILI9341_SPI,
  .i2c = {},
  .spi = {.sclk = 12, .mosi = 11, .cs = 10, .dc = 13, .rst = 14, .backlight = 21,
          .width = 320, .height = 240, .hz = 40000000,
          // With MV set, MY controls the horizontal direction in landscape and MX the
          // vertical one (flipped again in software by flip_frame_y). v0.5 showed the
          // picture mirrored left to right with MY set.
          .swap_xy = true, .mirror_x = true, .mirror_y = false, .invert_colors = true,
          .x_gap = 0, .y_gap = 0, .bgr = false, .sd_miso = 41, .sd_cs = 39, .backlight_pwm_hz = 20000, .flip_frame_y = true,
          .scan_sync = true},
  .buttons = kButtons,
  .button_count = sizeof(kButtons) / sizeof(kButtons[0]),
  .home_combo = BTN_L1 | BTN_R1,
  .home_combo_ms = 1500,
  .audio = {hal::AudioKind::I2S, 7, 9, 6, 15},
  .expander = {},
  .sticks = {.count = 1, .lx = 4, .ly = 5, .rx = -1, .ry = -1, .invert_y = false,  // turned on v0.5
             .left_as_dpad = true, .initial_span = 300, .invert_x = true},
  .touch = {.sda = 3, .scl = 8, .hz = 100000, .addr = 0x38, .swap_xy = true, .invert_x = false, .invert_y = true},
};

#if defined(ARCLET_STUDIO_S3)
const BoardDesc &studioKodeckDesc() { return kBoard; }
#else
const BoardDesc &boardDesc() { return kBoard; }
#endif

}  // namespace arclet

#endif
