// Game saves (spec 7.2): one file per player and game, /saves[N]/<id>.sav on Flash or SD. A file holds named records:
//   "#0".."#3"  save slots (SystemApi save_load/save_store)
//   "#E"        Arduboy EEPROM image (sdk/arduino EEPROM.h)
//   other names key-value entries (SystemApi kv_get/kv_set)
// The legacy API buffers small writes. Named saves stream into a replacement
// archive, which becomes visible only after a successful commit.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string>
#include <vector>
#include <arclet/system_api.h>
#include "achievement.h"

namespace arclet::saves {

constexpr uint32_t kDefaultQuota = 4096;  // bytes of record data per game

int32_t achievement(const char *, const char *, uint32_t, uint32_t);
std::vector<Achievement> awards(bool pending = false);
bool acknowledge(const Achievement &sent, Achievement incoming);
bool canEraseProfile();
bool eraseProfile();

bool begin();  // after hal::fsBegin()

// Select the active profile and volume. Called before the game starts.
void open(const char *game_id, uint32_t quota = kDefaultQuota, bool transient = false);
// Flush and forget. Called by the runner after the game is gone.
void close();

// Record access for the game (thread-safe). Return bytes copied / stored, 0 if
// the record does not exist, or a negative error.
enum : int32_t { kErrNoGame = -1, kErrBadName = -2, kErrQuota = -3 };
int32_t get(const char *name, void *buf, uint32_t size);
int32_t set(const char *name, const void *buf, uint32_t size);
int32_t erase(const char *name);
int32_t readNamed(const char *name, uint32_t offset, void *buf, uint32_t size);
int32_t listNamed(uint32_t index, ArcSaveEntry *entry);
int32_t deleteNamed(const char *name);
int32_t beginNamed(const char *name, uint32_t size);
int32_t appendNamed(const void *buf, uint32_t size);
int32_t finishNamed(int commit);

// Write dirty data to flash if it has been quiet long enough (or waited too long).
// Runs in the runner task, never in the game task.
void poll();
bool flush();

// Dev aid: list /saves on the serial console.
void list();
std::string directory();
bool available(const char *id);
void eraseAll();  // factory reset, including uninstalled games

// Library: a game's save file (not while it runs).
bool eraseGame(const char *game_id);
uint32_t bytesFor(const char *game_id);  // 0 = no saves
// During library scan, before a game runs: carry an older ID's save forward.
bool migrateGame(const std::string &old_id, const std::string &new_id);

}  // namespace arclet::saves
