// Arclet port glue: TinyDungeon was written for the Arduino IDE and prints a lot
// of debug information to the serial console. Arclet modules have no Arduino
// `Serial`; they log through SystemApi::log(). This shim keeps the upstream
// sources untouched and turns their debug output into either log lines or a
// no-op (ARCLET_SERIAL_LOG = 0 by default: the game prints every frame).
#pragma once

#include <Arduino.h>

#ifndef ARCLET_SERIAL_LOG
#define ARCLET_SERIAL_LOG 0
#endif

// Fallback for SDKs before A1/A3 were added to the Arduino subset; harmless
// when Arduino.h already defines them. TinyJoypadUtils.h names A1/A3 even
// though it never reads them on an Arduboy build (buttons come from Arduboy2).
#ifndef A1
#define A1 1
#endif
#ifndef A3
#define A3 3
#endif

class ArcSerial : public Print {
 public:
  void begin(unsigned long) {}
  void flush() {}
  size_t write(uint8_t c) override;
  using Print::write;

 private:
#if ARCLET_SERIAL_LOG
  char _line[128];
  size_t _length = 0;
#endif
};

extern ArcSerial Serial;
