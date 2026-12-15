// Arduino API subset for Arclet modules: what Arduboy games actually use.
// Everything goes through SystemApi; there is no direct hardware access.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <math.h>

#include <avr/pgmspace.h>
#include <arclet/system_api.h>

typedef bool boolean;
typedef uint8_t byte;
typedef uint16_t word;

// Arduboy runs at 16 MHz; some timing math in Arduboy2 depends on this value.
#define F_CPU 16000000UL

#define HIGH 1
#define LOW 0
#define INPUT 0
#define OUTPUT 1
#define INPUT_PULLUP 2
// Analog pin aliases. There is no ADC on Arclet (analogRead() returns 0), but
// sketches and Arduboy libraries still name the pins, so the aliases must exist.
#define A0 0
#define A1 1
#define A2 2
#define A3 3
#define A4 4
#define A5 5
#define A6 6
#define A7 7
// Arduino Leonardo TX/RX LEDs (nextFrameDEV() blinks them): nothing to light on Arclet.
#define TXLED0
#define TXLED1
#define RXLED0
#define RXLED1

#define PI 3.1415926535897932384626433832795
#define HALF_PI 1.5707963267948966192313216916398
#define TWO_PI 6.283185307179586476925286766559
#define DEG_TO_RAD 0.017453292519943295769236907684886
#define RAD_TO_DEG 57.295779513082320876798154814105

#define _BV(b) (1UL << (b))
#define bit(b) (1UL << (b))
#define bitRead(v, b) (((v) >> (b)) & 0x01)
#define bitSet(v, b) ((v) |= (1UL << (b)))
#define bitClear(v, b) ((v) &= ~(1UL << (b)))
#define bitWrite(v, b, x) ((x) ? bitSet(v, b) : bitClear(v, b))
#define lowByte(w) ((uint8_t)((w) & 0xff))
#define highByte(w) ((uint8_t)((w) >> 8))
#define sq(x) ((x) * (x))
#define radians(d) ((d) * DEG_TO_RAD)
#define degrees(r) ((r) * RAD_TO_DEG)

#ifdef __cplusplus
// AVR Arduino defines these as macros; templates keep the semantics without double evaluation.
// Return by value: decltype(a < b ? a : b) would be T& for equal types, a reference
// to the by-value parameter (dangling). Same result type as the Arduino macro.
template <class T, class U> using arc_minmax_t = decltype(true ? T() : U());
template <class T, class U> constexpr arc_minmax_t<T, U> min(T a, U b) { return b < a ? b : a; }
template <class T, class U> constexpr arc_minmax_t<T, U> max(T a, U b) { return a < b ? b : a; }
template <class T, class L, class H> constexpr T constrain(T x, L lo, H hi) { return x < lo ? lo : (x > hi ? hi : x); }
#endif
// Same as AVR Arduino: a macro, so it works for every numeric type.
#undef abs
#define abs(x) ((x) > 0 ? (x) : -(x))

#ifdef __cplusplus
extern "C" {
#endif

// Set by the module runtime before the sketch starts.
extern const SystemApi *arc_sys;

unsigned long millis(void);
unsigned long micros(void);
void delay(unsigned long ms);
void delayMicroseconds(unsigned int us);
void yield(void);

static inline void pinMode(uint8_t, uint8_t) {}
static inline void digitalWrite(uint8_t, uint8_t) {}
static inline int digitalRead(uint8_t) { return LOW; }
static inline int analogRead(uint8_t) { return 0; }
static inline void analogWrite(uint8_t, int) {}

void setup(void);
void loop(void);

#ifdef __cplusplus
}

long random(long max);
long random(long min, long max);
void randomSeed(unsigned long seed);
long map(long x, long in_min, long in_max, long out_min, long out_max);

#include "WString.h"
#include "Print.h"
#endif
