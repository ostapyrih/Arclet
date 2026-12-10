// Hardware profile: everything board-specific lives here, never in drivers or games.
#pragma once
#include <stdint.h>

namespace arclet {

enum class DisplayKind : uint8_t { SH1106_I2C, SSD1306_I2C };

// Virtual buttons as seen by the system and by games.
enum Button : uint16_t {
  BTN_UP    = 1 << 0,
  BTN_DOWN  = 1 << 1,
  BTN_LEFT  = 1 << 2,
  BTN_RIGHT = 1 << 3,
  BTN_A     = 1 << 4,
  BTN_B     = 1 << 5,
  BTN_HOME  = 1 << 6,  // physical button or system combo
};

// Where sound goes. Games never see this: they use the tone/mixer API, and the
// same game sounds on any board (or is silent on a board without a speaker).
enum class AudioKind : uint8_t {
  NONE,        // no speaker: tones are still timed, just not heard
  PIEZO_LEDC,  // square wave on one GPIO (passive piezo or a transistor + small speaker)
  // planned with the mixer: DAC_INTERNAL (GPIO 25/26), I2S (e.g. MAX98357A)
};

struct AudioOutput {
  AudioKind kind;
  int8_t pin;   // PIEZO_LEDC: the output GPIO
};

struct ButtonPin {
  Button button;
  int8_t gpio;          // wired to GND, internal pull-up
};

struct HardwareProfile {
  const char *name;
  DisplayKind display;
  int8_t i2c_sda;
  int8_t i2c_scl;
  uint32_t i2c_hz;
  uint8_t i2c_addr;
  const ButtonPin *buttons;   // nullptr + count 0 = "buttons: none" (gamepad-first)
  uint8_t button_count;
  uint16_t home_combo;        // held together for home_combo_ms = HOME
  uint16_t home_combo_ms;
  AudioOutput audio;
};

// The active profile, chosen at build time (see hardware/profiles/).
const HardwareProfile &profile();

}  // namespace arclet
