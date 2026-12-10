// Breadboard prototype: ESP32-WROOM DevKit (bottom pin row only),
// 1.3" SH1106 OLED on I2C, 6 tact buttons to GND, no speaker. Class "Core".
#include "boards/board.h"

#if defined(ARCLET_BOARD_BREADBOARD_MONO)

namespace arclet {

static const ButtonPin kButtons[] = {
  {BTN_LEFT, 4}, {BTN_UP, 16}, {BTN_DOWN, 17}, {BTN_RIGHT, 18}, {BTN_B, 19}, {BTN_A, 23},
};

static const BoardDesc kBoard = {
  .id = "breadboard-mono",
  .name = "Breadboard (ESP32 + SH1106)",
  .display = DisplayKind::SH1106_I2C,
  // 1 MHz: ~81 FPS full frames (400 kHz gives only ~37)
  .i2c = {.sda = 21, .scl = 22, .hz = 1000000, .addr = 0x3C, .rst = -1, .power_pin = -1, .power_on_level = false},
  .spi = {},
  .buttons = kButtons,
  .button_count = sizeof(kButtons) / sizeof(kButtons[0]),
  .home_combo = BTN_UP | BTN_DOWN | BTN_A | BTN_B,  // no HOME button: system combo (spec 6.2)
  .home_combo_ms = 1500,
  .audio = {hal::AudioKind::NONE, -1, -1, -1, -1},  // a piezo would be {PIEZO, 5, -1, -1, -1}
};

const BoardDesc &boardDesc() { return kBoard; }

}  // namespace arclet

#endif
