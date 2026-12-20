// Breadboard prototype: ESP32-WROOM DevKit (bottom pin row only),
// 1.3" SH1106 OLED on I2C, 6 tact buttons to GND, no speaker. Class "Core".
#include "boards/board.h"

#if defined(ARCLET_BOARD_BREADBOARD_MONO) || defined(ARCLET_STUDIO_S3)

namespace arclet {

static const ButtonPin kButtons[] = {
  {BTN_LEFT, 4}, {BTN_UP, 16}, {BTN_DOWN, 17}, {BTN_RIGHT, 18}, {BTN_B, 19}, {BTN_A, 23},
};

static const BoardDesc kBoard = {
#if defined(ARCLET_STUDIO_S3)
  .id = "breadboard-mono",
  .name = "Studio Mono (ESP32-S3 + 128x64)",
#elif defined(ARCLET_STUDIO_BREADBOARD_COLOR)
  .id = "breadboard-color",
  .name = "Breadboard (ESP32 + 128x64 color)",
#elif defined(ARCLET_STUDIO_QEMU) && !defined(ARCLET_STUDIO_BREADBOARD_MONO)
  .id = "studio-esp32",
  .name = "Studio ESP32 (QEMU RGB)",
#else
  .id = "breadboard-mono",
  .name = "Breadboard (ESP32 + SH1106)",
#endif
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

#if defined(ARCLET_STUDIO_S3)
const BoardDesc &studioMonoDesc() { return kBoard; }
#else
const BoardDesc &boardDesc() { return kBoard; }
#endif

}  // namespace arclet

#endif
