// ArduboyTones-compatible API for Arclet (own implementation, same interface as
// https://github.com/MLXXXp/ArduboyTones so sketches build unchanged).
// The system plays the tones (SystemApi tone/tone_sequence); there is one
// voice, so the high-volume flag and volumeMode() have no audible effect.
// Durations are passed on as milliseconds (the original counts 1/1024 s: ~2%).
#pragma once
#include <Arduino.h>

#include "ArduboyTonesPitches.h"

#define TONES_END 0x8000
#define TONES_REPEAT 0x8001
#define TONE_HIGH_VOLUME 0x8000
#define VOLUME_IN_TONE 0
#define VOLUME_ALWAYS_NORMAL 1
#define VOLUME_ALWAYS_HIGH 2

class ArduboyTones {
 public:
  // outEnable: returns whether sound is on (usually arduboy.audio.enabled).
  ArduboyTones(bool (*outEnable)());

  static void tone(uint16_t freq, uint16_t dur = 0);
  static void tone(uint16_t freq1, uint16_t dur1, uint16_t freq2, uint16_t dur2);
  static void tone(uint16_t freq1, uint16_t dur1, uint16_t freq2, uint16_t dur2, uint16_t freq3,
                   uint16_t dur3);
  static void tones(const uint16_t *tones);  // PROGMEM on the Arduboy; plain memory here
  static void tonesInRAM(uint16_t *tones);
  static void noTone();
  static void volumeMode(uint8_t mode);
  static bool playing();
};
