// Arclet replacement for Arduboy2Core.h: same public API as upstream 6.0,
// backed by SystemApi instead of ATmega32U4 registers.
#ifndef ARDUBOY2_CORE_H
#define ARDUBOY2_CORE_H

#include <Arduino.h>
#include <avr/power.h>
#include <avr/sleep.h>

#define ARDUBOY_10

#define RGB_ON LOW
#define RGB_OFF HIGH

#define RED_LED 10
#define GREEN_LED 11
#define BLUE_LED 9

#define LEFT_BUTTON _BV(5)
#define RIGHT_BUTTON _BV(6)
#define UP_BUTTON _BV(7)
#define DOWN_BUTTON _BV(4)
#define A_BUTTON _BV(3)
#define B_BUTTON _BV(2)

#define PIN_SPEAKER_1 5
#define PIN_SPEAKER_2 13

// Arduboy2Audio toggles these "registers"; on Arclet they are plain variables.
extern volatile uint8_t arc_fake_reg;
#define SPEAKER_1_DDR arc_fake_reg
#define SPEAKER_2_DDR arc_fake_reg
#define SPEAKER_1_BIT 0
#define SPEAKER_2_BIT 1

#define OLED_PIXELS_INVERTED 0xA7
#define OLED_PIXELS_NORMAL 0xA6
#define OLED_ALL_PIXELS_ON 0xA5
#define OLED_PIXELS_FROM_RAM 0xA4
#define OLED_VERTICAL_FLIPPED 0xC0
#define OLED_VERTICAL_NORMAL 0xC8
#define OLED_HORIZ_FLIPPED 0xA0
#define OLED_HORIZ_NORMAL 0xA1

#define WIDTH 128
#define HEIGHT 64
#define COLUMN_ADDRESS_END (WIDTH - 1) & 127
#define PAGE_ADDRESS_END ((HEIGHT / 8) - 1) & 7

// Sketches use this to drop the USB stack on AVR. Arclet has no USB stack in games.
#define ARDUBOY_NO_USB

class Arduboy2NoUSB {};

class Arduboy2Core : public Arduboy2NoUSB {
  friend class Arduboy2Ex;

 public:
  static void idle();
  static void LCDDataMode() {}
  static void LCDCommandMode() {}
  static void SPItransfer(uint8_t) {}
  static uint8_t SPItransferAndRead(uint8_t) { return 0; }
  static void displayOff() {}
  static void displayOn() {}
  static constexpr uint8_t width() { return WIDTH; }
  static constexpr uint8_t height() { return HEIGHT; }
  static uint8_t buttonsState();
  static void paint8Pixels(uint8_t) {}
  static void paintScreen(const uint8_t *image);
  static void paintScreen(uint8_t image[], bool clear = false);
  static void blank();
  static void invert(bool) {}
  static void allPixelsOn(bool) {}
  static void flipVertical(bool) {}
  static void flipHorizontal(bool) {}
  static void sendLCDCommand(uint8_t) {}
  static void setRGBled(uint8_t, uint8_t, uint8_t) {}
  static void setRGBled(uint8_t, uint8_t) {}
  static void freeRGBled() {}
  static void digitalWriteRGB(uint8_t, uint8_t, uint8_t) {}
  static void digitalWriteRGB(uint8_t, uint8_t) {}
  static void boot() {}
  static void safeMode() {}
  static unsigned long generateRandomSeed();
  static void delayShort(uint16_t ms) { delay(ms); }
  static void exitToBootloader() { arc_sys->exit_to_launcher(); }

 protected:
  static void setCPUSpeed8MHz() {}
  static void bootSPI() {}
  static void bootOLED() {}
  static void bootPins() {}
  static void bootPowerSaving() {}
  static const uint8_t lcdBootProgram[];
};

#endif
