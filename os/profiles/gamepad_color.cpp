// Gamepad-first colour build (spec 6.3): ESP32 DevKit + 2.4" ILI9341 320x240 SPI,
// no buttons at all ("buttons: none"), passive piezo. Input comes from a Bluetooth
// gamepad (Phase 4); until one connects the system asks for it.
// Also the reference for wiring an ILI9341: most modules are BGR.
#include "hal/profile.h"

#if defined(ARCLET_PROFILE_GAMEPAD_COLOR)

namespace arclet {

static const HardwareProfile kProfile = {
  "gamepad-color",
  DisplayKind::ILI9341_SPI,
  // sclk mosi cs dc rst bl, 320x240, 40 MHz, swap_xy mirror_x mirror_y invert, x_gap y_gap, bgr
  {18, 23, 5, 16, 17, 4, 320, 240, 40000000, true, false, false, false, 0, 0, true},
  -1, -1, 0, 0,  // no I2C display
  nullptr, 0,    // buttons: none
  BTN_UP | BTN_DOWN | BTN_A | BTN_B, 1500,  // the combo still works from a gamepad without HOME
  {AudioKind::PIEZO_LEDC, 25, -1, -1},
};

const HardwareProfile &profile() { return kProfile; }

}  // namespace arclet

#endif
