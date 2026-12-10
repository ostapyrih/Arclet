// Arduino core functions for modules, on top of SystemApi.
#include <Arduino.h>
#include <EEPROM.h>

extern "C" {

unsigned long millis(void) { return arc_sys->millis(); }
unsigned long micros(void) { return arc_sys->micros(); }
void delay(unsigned long ms) { arc_sys->delay_ms(ms); }
void delayMicroseconds(unsigned int us) {
  const uint32_t start = arc_sys->micros();
  while (arc_sys->micros() - start < us) {}
}
void yield(void) { arc_sys->delay_ms(0); }
}

EEPROMClass EEPROM;

// Same generator as avr-libc random() (Park-Miller), so seeded games behave the same.
static uint32_t g_seed = 1;
static long nextRandom() {
  int32_t hi = int32_t(g_seed) / 127773, lo = int32_t(g_seed) % 127773;
  int32_t x = 16807 * lo - 2836 * hi;
  if (x < 0) x += 0x7fffffff;
  g_seed = uint32_t(x);
  return x;  // already in [1, 0x7ffffffe], like avr-libc
}
long random(long max) { return max == 0 ? 0 : nextRandom() % max; }
long random(long min, long max) { return min >= max ? min : random(max - min) + min; }
void randomSeed(unsigned long seed) { if (seed) g_seed = seed; }
long map(long x, long in_min, long in_max, long out_min, long out_max) {
  return (x - in_min) * (out_max - out_min) / (in_max - in_min) + out_min;
}
