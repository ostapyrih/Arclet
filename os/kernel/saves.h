// Game saves (spec 7.2): one file per player and game on Flash or SD.
// Named saves stream into a replacement archive, published on successful commit.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string>
#include <vector>
#include <arclet/system_api.h>
#include "achievement.h"

namespace arclet::saves {

int32_t achievement(const char *, const char *, uint32_t, uint32_t);
std::vector<Achievement> awards(bool pending = false);
bool acknowledge(const Achievement &sent, Achievement incoming);
bool canEraseProfile();
bool eraseProfile();

bool begin();  // after hal::fsBegin()

// Select the active profile and volume. Called before the game starts.
void open(const char *game_id, bool transient = false);
// Discard any unfinished write. Called by the runner after the game is gone.
void close();

int32_t readNamed(const char *name, uint32_t offset, void *buf, uint32_t size);
int32_t listNamed(uint32_t index, ArcSaveEntry *entry);
int32_t deleteNamed(const char *name);
int32_t beginNamed(const char *name, uint32_t size);
int32_t appendNamed(const void *buf, uint32_t size);
int32_t finishNamed(int commit);

// Dev aid: list /saves on the serial console.
void list();
std::string directory();
bool available(const char *id);
bool eraseStartingWith(const char *prefix);  // every player's saves of these library IDs
void eraseAll();  // factory reset, including uninstalled games

// Library: a game's save file (not while it runs).
bool eraseGame(const char *game_id);
uint32_t bytesFor(const char *game_id);  // 0 = no saves

}  // namespace arclet::saves
