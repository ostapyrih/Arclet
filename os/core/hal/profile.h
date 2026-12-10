// Hardware profile: everything board-specific lives here, never in drivers or games.
#pragma once
#include <stdint.h>

namespace arclet {

enum class DisplayKind : uint8_t {
  SH1106_I2C,   // 128x64 mono
  SSD1306_I2C,  // 128x64 mono
  ST7789_SPI,   // colour, e.g. 320x240 (spec: the main colour display)
  ILI9341_SPI,  // colour 320x240; most modules want bgr = true
  ST7735_SPI,   // colour 160x128 / 160x80; small modules need x_gap / y_gap
};

inline bool isSpiColor(DisplayKind k) {
  return k == DisplayKind::ST7789_SPI || k == DisplayKind::ILI9341_SPI || k == DisplayKind::ST7735_SPI;
}

// SPI colour display wiring (ST7789, ILI9341, ST7735: one MIPI DCS driver).
struct SpiDisplay {
  int8_t sclk, mosi, cs, dc, rst, backlight;  // -1 = not connected
  uint16_t width, height;                     // after rotation
  uint32_t hz;                                // SPI clock, e.g. 40 or 80 MHz
  bool swap_xy, mirror_x, mirror_y, invert_colors;
  uint8_t x_gap, y_gap;  // where the visible area starts in controller RAM (ST7735 0.96": 26, 1)
  bool bgr;              // panel wired blue-first (typical for ILI9341 and ST7735)
};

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
  PIEZO_LEDC,  // square wave on one GPIO (passive piezo or a transistor + small speaker): channel 0 only
  DAC_INTERNAL,  // ESP32 8-bit DAC, GPIO 25 or 26, into an amplifier: all 4 channels
  I2S,         // I2S amplifier such as MAX98357A: all 4 channels
};

struct AudioOutput {
  AudioKind kind;
  int8_t pin;    // PIEZO_LEDC: output GPIO; DAC_INTERNAL: 25 or 26; I2S: data out (DIN)
  int8_t bclk;   // I2S only
  int8_t ws;     // I2S only (LRC)
};

struct ButtonPin {
  Button button;
  int8_t gpio;          // wired to GND, internal pull-up
};

struct HardwareProfile {
  const char *name;
  DisplayKind display;
  SpiDisplay spi;  // used when isSpiColor(display)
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

// The active profile, chosen at build time (see os/profiles/).
const HardwareProfile &profile();

}  // namespace arclet
