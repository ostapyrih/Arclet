// Developer mode (PLAN Phase 15). Without it a console runs games of the Store and invited
// Test builds only. With it any game can be put on it over USB, and the USB console works.
//
// Everything the mode brings is kept apart, so turning it off removes exactly that:
//   /dev/<id>.arc         a developer's game or driver, internal storage only
//   dev.<id>              its name in the library, so it stands next to the Store's version
//   /saves*/dev.<id>.*    its saves, internal storage only
#pragma once
#include <stdint.h>
#include <string.h>

#include <string>

namespace arclet::devmode {

constexpr const char *kDir = "/dev";
constexpr const char *kPrefix = "dev.";  // no package ID has a dot
inline bool owns(const char *library_id) { return !strncmp(library_id, kPrefix, 4); }
inline std::string libraryId(const std::string &package) { return kPrefix + package; }
inline std::string pathOf(const std::string &package) { return std::string(kDir) + "/" + package + ".arc"; }

// Firmware for work on the OS itself and Studio's virtual consoles are always in the mode.
// ARCLET_DEVMODE_SWITCH is a virtual console that starts without it, for the acceptance test.
constexpr bool kAlways =
#if !defined(ARCLET_DEVMODE_SWITCH) && ((defined(ARCLET_DEV_MODE) && ARCLET_DEV_MODE) || defined(ARCLET_STUDIO_QEMU))
    true;
#else
    false;
#endif

bool on();      // the one place that decides; needs hal::kv only
void begin();   // after saves::begin(): finishes a clean-up that a power cut stopped
bool enable();
// Erases the developer's games, drivers and saves, then turns the mode off. False: a file
// could not be erased, and the console tries again at its next start.
bool disable();
bool erase();   // the same without the switch, for a factory reset

}  // namespace arclet::devmode
