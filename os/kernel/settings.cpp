#include "kernel/settings.h"
#include "kernel/game_policy.h"

#include "boards/board.h"
#include "engine/mixer.h"
#include "hal/storage.h"
#include "system/zones.h"

namespace arclet::settings {

namespace {
Values g_values;
const Theme kThemes[] = {
    {"White on black", 0xFFFF, 0x0000},
    {"Amber", 0xFD20, 0x1000},
    {"Green phosphor", 0x47E8, 0x0080},
    {"Paper", 0x2104, 0xEF5B},
    {"Ice", 0xAFFF, 0x0010},
};
}  // namespace

Values &get() { return g_values; }

void selectPlayer(int slot) {
  g_values.players.active = slot;
  g_values.last_game = hal::kv::getStr(Profiles::key("last", slot).c_str(), "");
}

void load() {
  using namespace hal::kv;
  g_values.language = getInt("lang", 0);
  g_values.language_chosen = getInt("lang_set", 0) != 0;
  g_values.zone = getInt("tz", g_values.language == ARC_LANG_UK ? zones::kKyiv : zones::kUtc);
  g_values.zone_chosen = getInt("tz_set", 0) != 0;
  g_values.volume = getInt("volume", 7);
  g_values.brightness = getInt("bright", 3);
  g_values.theme = getInt("theme", 0);
  g_values.players.load([](const std::string &key) { return hal::kv::getStr(key.c_str(), ""); });
  selectPlayer(g_values.players.active);
  g_values.hidden = getStr("hidden", "");
  g_values.net_allowed = getStr("net_ok", "");
}

void save() {
  using namespace hal::kv;
  setInt("lang", g_values.language);
  setInt("lang_set", g_values.language_chosen ? 1 : 0);
  setInt("tz", g_values.zone);
  setInt("tz_set", g_values.zone_chosen ? 1 : 0);
  setInt("volume", g_values.volume);
  setInt("bright", g_values.brightness);
  setInt("theme", g_values.theme);
  setStr(Profiles::key("last", g_values.players.active).c_str(), g_values.last_game.c_str());
  setStr("hidden", g_values.hidden.c_str());
  setStr("net_ok", g_values.net_allowed.c_str());
}

void apply() {
  engine::mixer::setVolume(uint8_t(g_values.volume * 15 / 10));
  if (hal::DisplayDevice *d = board().display) {
    static const uint8_t kLevels[] = {16, 64, 160, 255};
    d->setBrightness(kLevels[(g_values.brightness < 1 ? 1 : g_values.brightness > 4 ? 4 : g_values.brightness) - 1]);
    const Theme &t = theme(g_values.theme);
    d->setTheme(t.fg, t.bg);
  }
}

void factoryReset() {
  { std::lock_guard<std::mutex> g(volumes::game_pref::lock);
    volumes::game_pref::repair=false; volumes::game_pref::rollback.clear();
    volumes::game_pref::loaded=false; volumes::game_pref::current={}; hal::kv::clearAll();
  }
  g_values = Values{};
  apply();
}

int themeCount() { return int(sizeof kThemes / sizeof kThemes[0]); }
const Theme &theme(int i) { return kThemes[(i < 0 || i >= themeCount()) ? 0 : i]; }

}  // namespace arclet::settings
