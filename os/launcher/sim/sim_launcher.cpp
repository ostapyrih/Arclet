// The launcher as a simulator "game" (studio/sim_build.py launcher): same code as on
// the console, with a desktop LauncherHost. Games are read from build/games/*.arc
// (or $ARCLET_SIM_GAMES); picking one only logs it.
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <map>
#include <string>
#include <vector>

#include <arclet/arc_format.h>
#include <arclet/system_api.h>

#include "launcher/launcher.h"

using namespace arclet::launcher;

namespace {
const SystemApi *g_sys;

class SimHost : public LauncherHost {
 public:
  std::vector<std::pair<ArcManifest, uint32_t>> games;
  std::map<std::string, int> s{{"lang", 0}, {"lang_set", 0}, {"volume", 7}, {"bright", 3}, {"theme", 0}};
  std::string last, msg, saved = "engine-demo";

  SimHost() {
    const char *dir = getenv("ARCLET_SIM_GAMES") ? getenv("ARCLET_SIM_GAMES") : "build/games";
    if (const char *l = getenv("ARCLET_SIM_LANG")) s["lang"] = atoi(l), s["lang_set"] = 1;
    if (const char *l = getenv("ARCLET_SIM_LAST")) last = l;
    std::vector<std::string> names;
    if (DIR *d = opendir(dir)) {
      while (dirent *e = readdir(d))
        if (strstr(e->d_name, ".arc")) names.push_back(e->d_name);
      closedir(d);
    }
    std::sort(names.begin(), names.end());
    for (auto &n : names) {
      FILE *f = fopen((std::string(dir) + "/" + n).c_str(), "rb");
      if (!f) continue;
      std::vector<uint8_t> b(1 << 20);
      b.resize(fread(b.data(), 1, b.size(), f));
      fclose(f);
      ArcHeader h;
      ArcManifest m;
      if (b.size() < sizeof h) continue;
      memcpy(&h, b.data(), sizeof h);
      if (h.magic != ARC_MAGIC || h.manifest_offset + sizeof m > b.size()) continue;
      memcpy(&m, b.data() + h.manifest_offset, sizeof m);
      games.push_back({m, uint32_t(b.size())});
    }
  }
  uint32_t navigation() override { return g_sys->buttons_pressed(); }
  bool oneButton() override { return false; }
  float holdProgress() override { return 0; }
  int gameCount() override { return int(games.size()); }
  GameEntry game(int i) override {
    const ArcManifest &m = games[size_t(i)].first;
    GameEntry e;
    e.id = m.id;
    e.title = s["lang"] == ARC_LANG_UK && m.title_uk[0] ? m.title_uk : m.title_en;
    e.author = m.author;
    e.version = m.game_version;
    e.size = games[size_t(i)].second;
    e.builtin = true;
    e.save_bytes = e.id == saved ? 312 : 0;
    // Pretend this is an Arduboy-class device: six buttons.
    const uint32_t lack = m.buttons_required & ~uint32_t(ARC_BTN_CORE);
    if (lack) e.missing = "buttons";
    return e;
  }
  bool deleteGame(const std::string &id) override {
    for (size_t i = 0; i < games.size(); i++)
      if (id == games[i].first.id) games.erase(games.begin() + long(i));
    printf("[launcher] delete game %s\n", id.c_str());
    return true;
  }
  bool deleteSaves(const std::string &id) override {
    printf("[launcher] delete saves of %s\n", id.c_str());
    if (id == saved) saved.clear();
    return true;
  }
  std::string message() override { return msg; }
  void clearMessage() override { msg.clear(); }
  int setting(const char *k) override { return s[k]; }
  void setSetting(const char *k, int v) override {
    s[k] = v;
    printf("[launcher] setting %s = %d\n", k, v);
  }
  int themeCount() override { return 3; }
  const char *themeName(int i) override { return i == 0 ? "White on black" : i == 1 ? "Amber" : "Green phosphor"; }
  std::string lastGame() override { return last; }
  void factoryReset() override {
    s = {{"lang", 0}, {"lang_set", 0}, {"volume", 7}, {"bright", 3}, {"theme", 0}};
    last.clear();
    printf("[launcher] factory reset\n");
  }
  SystemInfo info() override {
    SystemInfo i;
    i.version = "simulator";
    i.board = "Desktop simulator";
    i.chip = "host";
    i.storage_used = 12 * 1024, i.storage_total = 192 * 1024;
    i.games_used = 40 * 1024, i.games_total = 768 * 1024;
    i.ram_free = 180 * 1024;
    i.color = g_sys->display_class() == ARC_DISPLAY_COLOR;
    return i;
  }
  int battery() override { return 87; }
};
}  // namespace

extern "C" int game_main(const SystemApi *sys) {
  g_sys = sys;
  SimHost host;
  if (const char *m = getenv("ARCLET_SIM_MESSAGE")) host.msg = m;
  for (;;) {
    const std::string id = run(sys, host);
    printf("[launcher] start %s\n", id.c_str());
    host.last = id;
  }
}
