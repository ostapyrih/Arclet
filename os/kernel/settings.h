// System settings (spec 6.1, 6.4), kept in persistent key-value storage.
#pragma once
#include <stdint.h>

#include <string>
#include "profiles.h"

namespace arclet::settings {

struct Values {
  int language = 0;       // ARC_LANG_*; English by default
  bool language_chosen = false;  // false until the first-run screen has been answered
  int zone = 0;           // system/zones.h
  bool zone_chosen = false;  // by the player; until then it follows the language
  int volume = 7;         // 0..10
  int brightness = 3;     // 1..4
  int theme = 0;          // Arduboy colours on colour displays (index into themes())
  Profiles players;
  std::string last_game;  // for Continue
  std::string hidden;     // built-in games the player deleted: ",id,id,"
  std::string net_allowed;  // games the player let online: ",id,id," (spec 7.4)
};

Values &get();
void load();
void selectPlayer(int slot);
void save();
void apply();         // push volume, brightness, theme to the hardware
void factoryReset();  // settings back to defaults (saves are erased by the caller)

struct Theme {
  const char *name;
  uint16_t fg, bg;  // RGB565
};
int themeCount();
const Theme &theme(int i);

}  // namespace arclet::settings
