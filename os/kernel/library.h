// Game library (spec 6.1 Library): built-in games (inside the firmware image) and
// games installed on the "games" volume (/<id>.arc; the Store adds them in Phase 5).
#pragma once
#include <stddef.h>
#include <stdint.h>

#include <string>
#include <vector>

#include <arclet/arc_format.h>

#include "kernel/import_registry.h"
#include "kernel/loader/driver_pick.h"

namespace arclet::library {

struct Game {
  std::string id;
  ArcManifest manifest = {};
  uint32_t size = 0;
  bool builtin = false;
  const uint8_t *image = nullptr;  // built-in: in flash
  std::string path;                // installed: on the games volume
  uint32_t save_bytes = 0;
  bool card = false;
  imported::Runtime runtime = imported::Runtime::Native;
  bool incompatible = false;  // installed for a different emulator image version
  bool importedGame() const { return runtime != imported::Runtime::Native; }
  bool developer = false;     // put here in developer mode (devmode.h); id is dev.<package>
  loader::DriverFacts driver;  // a driver: what it provides and needs
};

// Only signed Store metadata supplies pixels. These optional sidecars never
// participate in package verification and are not needed to launch a game.
void cacheIcon(const std::string &id, const std::string &base64);
std::vector<uint8_t> icon(const std::string &id);
void moveIcon(const std::string &id, bool fromCard);

void scan();  // after hal::fsBegin(); again after installs / deletes
uint32_t revision();  // counts scans
const std::vector<Game> &games();
// The installed driver to use for `provides` (ARC_DRIVER_*) at interface `version` on this
// hardware (caps::hardware()), by the one rule of driver_pick.h; nullptr if none fits.
const Game *driver(uint8_t provides, uint8_t version, uint32_t hardware);
const Game *find(const char *id);

// Image of a game, ready for the loader. Built-in: a pointer into flash;
// installed: read into `buf`. Returns nullptr on failure.
const uint8_t *image(const Game &g, std::vector<uint8_t> &buf, size_t &size);

bool remove(const char *id);  // installed: file deleted; built-in: hidden
void restoreBuiltins();       // un-hide every built-in game

}  // namespace arclet::library
