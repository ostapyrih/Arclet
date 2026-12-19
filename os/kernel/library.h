// Game library (spec 6.1 Library): built-in games (inside the firmware image) and
// games installed on the "games" volume (/<id>.arc; the Store adds them in Phase 5).
#pragma once
#include <stddef.h>
#include <stdint.h>

#include <string>
#include <vector>

#include <arclet/arc_format.h>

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
  bool java = false;
  bool incompatible = false;  // installed for a different emulator image version
};

// Only signed Store metadata supplies pixels. These optional sidecars never
// participate in package verification and are not needed to launch a game.
void cacheIcon(const std::string &id, const std::string &base64);
std::vector<uint8_t> icon(const std::string &id);
void moveIcon(const std::string &id, bool fromCard);

void scan();  // after hal::fsBegin(); again after installs / deletes
uint32_t revision();  // counts scans
const std::vector<Game> &games();
// An installed driver that provides `feature` (ARC_FEAT_3D), or nullptr.
const Game *driver(uint32_t feature);
const Game *find(const char *id);

// Image of a game, ready for the loader. Built-in: a pointer into flash;
// installed: read into `buf`. Returns nullptr on failure.
const uint8_t *image(const Game &g, std::vector<uint8_t> &buf, size_t &size);

bool remove(const char *id);  // installed: file deleted; built-in: hidden
void restoreBuiltins();       // un-hide every built-in game

}  // namespace arclet::library
