#ifndef Arglib_h
#define Arglib_h

// Compatibility shim. Arduventure shipped with Arglib, a hardware-specific fork
// of the Arduboy library that pokes AVR registers and drives the display over
// raw SPI. Arclet implements the Arduboy2 API instead (see
// sdk/docs/en/porting-arduboy.md), so the sketch is pointed at Arduboy2 here and
// the original Arglib.cpp is not built.
//
// The sketch declares `Arduboy arduboy;` in globals.h; Arduboy2 exposes the same
// drawing, input and timing calls the game uses.
#include <Arduino.h>
#include <EEPROM.h>
#include <Arduboy2.h>

using Arduboy = Arduboy2;

#endif
