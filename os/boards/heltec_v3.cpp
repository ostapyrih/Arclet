// Heltec WiFi LoRa 32 V3: ESP32-S3FN8 (8 MB flash, no PSRAM), 0.96" SSD1306 128x64 on
// I2C (SDA 17, SCL 18, reset 21) powered through Vext (GPIO 36, on when LOW). The only
// button is PRG (GPIO 0): it is HOME. No d-pad, A or B: a gamepad-first board (spec 6.3)
// that pairs the first Bluetooth gamepad it finds. The LoRa radio is not used.
#include "boards/board.h"

#if defined(ARCLET_BOARD_HELTEC_V3)

namespace arclet {

static const ButtonPin kButtons[] = {
  {BTN_HOME, 0},  // PRG
};

static const BoardDesc kBoard = {
  .id = "heltec-v3",
  .name = "Heltec WiFi LoRa 32 V3",
  .display = DisplayKind::SSD1306_I2C,
  .i2c = {.sda = 17, .scl = 18, .hz = 1000000, .addr = 0x3C, .rst = 21, .power_pin = 36, .power_on_level = false},
  .spi = {},
  .buttons = kButtons,
  .button_count = sizeof(kButtons) / sizeof(kButtons[0]),
  .home_combo = BTN_UP | BTN_DOWN | BTN_A | BTN_B,  // from a gamepad without a HOME button
  .home_combo_ms = 1500,
  .audio = {hal::AudioKind::NONE, -1, -1, -1, -1},
};

const BoardDesc &boardDesc() { return kBoard; }

}  // namespace arclet

#endif
