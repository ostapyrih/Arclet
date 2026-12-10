// Arduino entry points of the ESP32 port: the kernel takes over from here.
#include <Arduino.h>

#include "kernel/kernel.h"

void setup() {
  Serial.begin(115200);
  delay(100);
  arclet::kernel::setup();
}

void loop() { arclet::kernel::loop(); }
