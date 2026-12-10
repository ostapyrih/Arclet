// Arclet backend for BeepPin1/BeepPin2. No speaker on the prototype yet:
// timing is kept (tone durations count down) so games behave the same.
#include <Arduino.h>  // upstream Arduboy2Beep.h expects it first
#include "Arduboy2Beep.h"

uint8_t BeepPin1::duration = 0;
uint8_t BeepPin2::duration = 0;

void BeepPin1::begin() {}
void BeepPin1::tone(uint16_t) { duration = 0; }
void BeepPin1::tone(uint16_t, uint8_t dur) { duration = dur; }
void BeepPin1::timer() { if (duration && --duration == 0) noTone(); }
void BeepPin1::noTone() { duration = 0; }

void BeepPin2::begin() {}
void BeepPin2::tone(uint16_t) { duration = 0; }
void BeepPin2::tone(uint16_t, uint8_t dur) { duration = dur; }
void BeepPin2::timer() { if (duration && --duration == 0) noTone(); }
void BeepPin2::noTone() { duration = 0; }
