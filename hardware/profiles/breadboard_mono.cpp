// Breadboard prototype: ESP32-WROOM DevKit (bottom pin row only),
// 1.3" SH1106 OLED on I2C, 6 tact buttons to GND.
#include "hal/profile.h"

#if defined(ARCLET_PROFILE_BREADBOARD_MONO)

namespace arclet {

static const ButtonPin kButtons[] = {
  {BTN_LEFT, 4}, {BTN_UP, 16}, {BTN_DOWN, 17}, {BTN_RIGHT, 18}, {BTN_B, 19}, {BTN_A, 23},
};

static const HardwareProfile kProfile = {
  "breadboard-mono",
  DisplayKind::SH1106_I2C,
  21, 22, 1000000, 0x3C,  // 1 MHz: ~81 FPS full frames (400 kHz gives only ~37)
  kButtons, sizeof(kButtons) / sizeof(kButtons[0]),
  BTN_LEFT | BTN_RIGHT, 1000,  // no HOME button: hold LEFT+RIGHT for 1 s
  -1,
};

const HardwareProfile &profile() { return kProfile; }

}  // namespace arclet

#endif
