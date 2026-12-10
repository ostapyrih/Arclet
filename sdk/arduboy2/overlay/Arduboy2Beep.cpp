// Arclet backend for BeepPin1/BeepPin2: both "pins" drive the system tone voice
// (one piezo). Counts convert back to Hz with the Arduboy timer formulas; the
// duration still counts down in timer() calls (frames), like on the Arduboy.
#include <Arduino.h>  // upstream Arduboy2Beep.h expects it first
#include "Arduboy2Beep.h"
#include "Arduboy2Audio.h"

uint8_t BeepPin1::duration = 0;
uint8_t BeepPin2::duration = 0;

static void play(uint32_t hz) {
  if (Arduboy2Audio::enabled()) arc_sys->tone(hz, 0);  // audio off = pins are inputs on the Arduboy
}

void BeepPin1::begin() {}
void BeepPin1::tone(uint16_t count) { tone(count, 0); }
void BeepPin1::tone(uint16_t count, uint8_t dur) {
  duration = dur;
  play(1000000UL / (count + 1));
}
void BeepPin1::timer() { if (duration && --duration == 0) noTone(); }
void BeepPin1::noTone() {
  duration = 0;
  arc_sys->tone(0, 0);
}

void BeepPin2::begin() {}
void BeepPin2::tone(uint16_t count) { tone(count, 0); }
void BeepPin2::tone(uint16_t count, uint8_t dur) {
  duration = dur;
  play(62500UL / (count + 1));
}
void BeepPin2::timer() { if (duration && --duration == 0) noTone(); }
void BeepPin2::noTone() {
  duration = 0;
  arc_sys->tone(0, 0);
}
