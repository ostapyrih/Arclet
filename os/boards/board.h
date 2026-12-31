// Board description: everything board-specific is data here (spec 3.5).
// One os/boards/<board>.cpp per board fills a BoardDesc; board.cpp turns it into
// devices (drivers on hal buses). Drivers and games never hard-code pins.
#pragma once
#include <stdint.h>

#include "hal/devices.h"
#include "hal/features.h"
#include "hal/hal.h"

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

// I2C mono display wiring.
struct I2cDisplay {
  int8_t sda, scl;
  uint32_t hz;
  uint8_t addr;
  int8_t rst;          // -1 = not connected
  int8_t power_pin;    // -1 = always powered (Heltec V3: Vext, GPIO 36, on when LOW)
  bool power_on_level;
};

// SPI colour display wiring (ST7789, ILI9341, ST7735: one MIPI DCS driver).
struct SpiDisplay {
  int8_t sclk, mosi, cs, dc, rst, backlight;  // -1 = not connected
  uint16_t width, height;                     // after rotation
  uint32_t hz;                                // SPI clock, e.g. 40 or 80 MHz
  bool swap_xy, mirror_x, mirror_y, invert_colors;
  uint8_t x_gap, y_gap;  // where the visible area starts in controller RAM (ST7735 0.96": 26, 1)
  bool bgr;              // panel wired blue-first (typical for ILI9341 and ST7735)
  int8_t sd_miso = -1, sd_cs = -1;  // optional microSD on the panel's SPI bus
  uint32_t backlight_pwm_hz = 0;  // 0 = GPIO on/off
  bool flip_frame_y = false;     // reverse frame rows without changing panel registers
  bool scan_sync = false;        // the panel answers on sd_miso: follow its refresh (drivers/mipi_dcs.h)
};

// Virtual buttons: the game bits are ARC_BTN_* (system_api.h); HOME is the system's.
enum Button : uint32_t {
  BTN_UP = 1u << 0,
  BTN_DOWN = 1u << 1,
  BTN_LEFT = 1u << 2,
  BTN_RIGHT = 1u << 3,
  BTN_A = 1u << 4,
  BTN_B = 1u << 5,
  BTN_X = 1u << 6,
  BTN_Y = 1u << 7,
  BTN_L1 = 1u << 8,
  BTN_R1 = 1u << 9,
  BTN_L2 = 1u << 10,
  BTN_R2 = 1u << 11,
  BTN_START = 1u << 12,
  BTN_SELECT = 1u << 13,
  BTN_L3 = 1u << 14,
  BTN_R3 = 1u << 15,
  BTN_GAME_MASK = 0xFFFFu,
  BTN_CORE = BTN_UP | BTN_DOWN | BTN_LEFT | BTN_RIGHT | BTN_A | BTN_B,  // what the system needs
  BTN_HOME = 1u << 16,  // physical button or system combo; never seen by games
};

struct ButtonPin {
  uint32_t button;
  int8_t gpio;  // wired to GND, internal pull-up
};

// 16-bit I2C port expander (PCA9555 / TCA9555), buttons wired to GND.
struct I2cExpander {
  int8_t sda, scl;
  uint32_t hz;
  uint8_t addr;       // 0 = no expander
  int8_t int_pin;     // change interrupt, active low; -1 = poll every sample
  uint32_t map[16];   // button for input bit 0..15 (P0.0 .. P1.7); 0 = unused
};

// Analog sticks: X/Y pins of the left and right stick (-1 = absent).
struct Sticks {
  uint8_t count;  // 0, 1 or 2
  int8_t lx, ly, rx, ry;
  bool invert_y;  // ADC grows upwards on this board (Arclet sticks: y negative = up)
  bool left_as_dpad = false;
  uint16_t initial_span = 1200;  // initial reach on either side of center, in ADC counts
  bool invert_x = false;  // stick mounted turned: X grows to the left
};

// Capacitive touch panel on I2C (FT6336U). Its axes are turned into the display's: first
// swapped, then inverted.
struct TouchPanel {
  int8_t sda, scl;
  uint32_t hz;
  uint8_t addr;  // 0 = no touch panel
  bool swap_xy, invert_x, invert_y;
};

struct BoardDesc {
  const char *id;    // e.g. "breadboard-mono", "heltec-v3", "h1_s3_r1"
  const char *name;  // shown in About
  DisplayKind display;
  I2cDisplay i2c;  // used for SH1106 / SSD1306
  SpiDisplay spi;  // used when isSpiColor(display)
  const ButtonPin *buttons;  // nullptr + count 0 = "buttons: none" (gamepad-first)
  uint8_t button_count;
  uint32_t home_combo;  // held together for home_combo_ms = HOME
  uint16_t home_combo_ms;
  hal::AudioOutput audio;
  I2cExpander expander;  // optional, more buttons (Arclet H1: all 16 game buttons)
  Sticks sticks;         // optional
  // ARC_HW_* soldered on beyond what the kernel finds by itself (display, PSRAM, SD,
  // audio, Wi-Fi, gamepads): accelerators and fixed add-on modules. Drivers are picked by it.
  uint32_t hardware = 0;
  TouchPanel touch = {};  // optional; its driver is built where hal/features.h says so
};

// The board this firmware was built for (os/boards/<board>.cpp).
const BoardDesc &boardDesc();

// Devices built from the description (os/boards/board.cpp).
struct Board {
  hal::DisplayDevice *display = nullptr;  // nullptr if it did not start
  static constexpr int kMaxInputs = 4;
  hal::InputDevice *inputs[kMaxInputs] = {};
  int input_count = 0;
  hal::TouchDevice *touch = nullptr;
};
Board &boardInit();  // once, at boot
Board &board();

}  // namespace arclet
