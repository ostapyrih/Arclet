// Gamepad-first colour build (spec 6.3): ESP32 DevKit + 2.4" ILI9341 320x240 SPI,
// no buttons at all ("buttons: none"), passive piezo. Input comes from a Bluetooth
// gamepad (Phase 4); until one connects the system asks for it.
// Also the reference for wiring an ILI9341: most modules are BGR.
#include "boards/board.h"

#if defined(ARCLET_BOARD_GAMEPAD_COLOR)

namespace arclet {

static const BoardDesc kBoard = {
  .id = "gamepad-color",
  .name = "DevKit + ILI9341, gamepad only",
  .display = DisplayKind::ILI9341_SPI,
  .i2c = {-1, -1, 0, 0, -1, -1, false},
  .spi = {.sclk = 18, .mosi = 23, .cs = 5, .dc = 16, .rst = 17, .backlight = 4, .width = 320, .height = 240,
          .hz = 40000000, .swap_xy = true, .mirror_x = false, .mirror_y = false, .invert_colors = false,
          .x_gap = 0, .y_gap = 0, .bgr = true},
  .buttons = nullptr,  // buttons: none
  .button_count = 0,
  .home_combo = BTN_UP | BTN_DOWN | BTN_A | BTN_B,  // still works from a gamepad without HOME
  .home_combo_ms = 1500,
  .audio = {hal::AudioKind::PIEZO, 25, -1, -1, -1},
};

const BoardDesc &boardDesc() { return kBoard; }

}  // namespace arclet

#endif
