// Reference colour board (spec 3.1): ESP32 DevKit V1 + 2.0-2.4" ST7789 320x240 SPI
// display, 6 buttons, I2S amplifier (MAX98357A). Pins avoid the strapping pins
// where possible. Not built by default: `pio run -e devkit-color`.
#include "hal/profile.h"

#if defined(ARCLET_PROFILE_DEVKIT_COLOR)

namespace arclet {

static const ButtonPin kButtons[] = {
  {BTN_UP, 32}, {BTN_DOWN, 33}, {BTN_LEFT, 27}, {BTN_RIGHT, 14}, {BTN_A, 13}, {BTN_B, 21},  // to GND, internal pull-ups
};

static const HardwareProfile kProfile = {
  "devkit-color",
  DisplayKind::ST7789_SPI,
  {18, 23, 5, 16, 17, 4, 320, 240, 40000000, true, true, false, true},
  -1, -1, 0, 0,  // no I2C display
  kButtons, sizeof(kButtons) / sizeof(kButtons[0]),
  BTN_UP | BTN_DOWN | BTN_A | BTN_B, 1500,
  {AudioKind::I2S, 22, 26, 25},
};

const HardwareProfile &profile() { return kProfile; }

}  // namespace arclet

#endif
