// Arclet H1, board rev 1 (Arclet-Hardware repo, consoles/h1/s3/docs/arclet_h1_spec.md): ESP32-S3-WROOM-1-N16R8,
// 320x240 IPS SPI display, all 16 game buttons on a PCA9555 plus a direct HOME
// button, two Hall-effect analog sticks, I2S amplifier. Class "Full".
// Not yet built: pins follow the rev 1 pin map draft. `pio run -e h1-s3-r1`.
#include "boards/board.h"

#if defined(ARCLET_BOARD_H1_S3_R1) || defined(ARCLET_STUDIO_S3)

namespace arclet {

static const ButtonPin kButtons[] = {
  {BTN_HOME, 13},  // direct GPIO, outside the expander: works even if the I2C bus hangs
};

static const BoardDesc kBoard = {
  .id = "h1_s3_r1",
  .name = "Arclet H1 rev 1",
  .display = DisplayKind::ST7789_SPI,  // panel not chosen yet; most 320x240 IPS SPI panels are ST7789
  .i2c = {-1, -1, 0, 0, -1, -1, false},
  .spi = {.sclk = 12, .mosi = 11, .cs = 10, .dc = 9, .rst = 8, .backlight = 14, .width = 320, .height = 240,
          .hz = 80000000, .swap_xy = true, .mirror_x = true, .mirror_y = false, .invert_colors = true,
          .x_gap = 0, .y_gap = 0, .bgr = false},
  .buttons = kButtons,
  .button_count = sizeof(kButtons) / sizeof(kButtons[0]),
  .home_combo = 0,  // there is a HOME button
  .home_combo_ms = 0,
  .audio = {hal::AudioKind::I2S, 17, 15, 16, 18},
  .expander = {.sda = 47, .scl = 48, .hz = 400000, .addr = 0x20, .int_pin = 21,
               .map = {BTN_UP, BTN_DOWN, BTN_LEFT, BTN_RIGHT,  // P0.0-3: DU DD DL DR
                       BTN_A, BTN_B, BTN_X, BTN_Y,             // P0.4-7
                       BTN_L1, BTN_L2, BTN_R1, BTN_R2,         // P1.0-3: SL1 SL2 SR1 SR2
                       BTN_START, BTN_SELECT,                  // P1.4-5
                       BTN_L3, BTN_R3}},                       // P1.6-7: LSW RSW
  .sticks = {.count = 2, .lx = 1, .ly = 2, .rx = 4, .ry = 5, .invert_y = false},
};

#if defined(ARCLET_STUDIO_S3)
const BoardDesc &studioH1Desc() { return kBoard; }
#else
const BoardDesc &boardDesc() { return kBoard; }
#endif

}  // namespace arclet

#endif
