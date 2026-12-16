#pragma once
#include <stddef.h>
#include <stdint.h>

// OS-private journal in internal LittleFS; not a save, game API, SD or OTA file.
namespace arclet::hal::playlog {
inline constexpr uint8_t slots = 16;  // lazily used slots per local profile
inline constexpr int missing = -2;
bool available();
bool admit(int profile);  // free-space check and lazy mkdir, only before gameplay
int read(int profile, uint8_t slot, void *out, size_t max);
bool replace(int profile, uint8_t slot, const void *bytes, size_t len);
bool append(int profile, uint8_t slot, uint8_t marker);
bool remove(int profile, uint8_t lane);
}
