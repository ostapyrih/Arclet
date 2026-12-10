#pragma once
// F("...") strings: flash and RAM are one address space on ESP32.
class __FlashStringHelper;
#define F(s) (reinterpret_cast<const __FlashStringHelper *>(PSTR(s)))
#define FPSTR(p) (reinterpret_cast<const __FlashStringHelper *>(p))
