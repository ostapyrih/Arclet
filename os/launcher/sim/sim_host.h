// A desktop LauncherHost for the simulator: optional games from $ARCLET_SIM_GAMES,
// a pretend network, system update and store that change over frames.
// Used by the launcher simulator and by system apps (the Store) in the simulator.
#pragma once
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

namespace arclet::launcher::sim {
inline const ArcSys *g_sys;


class SimHost : public LauncherHost {
 public:
  std::vector<std::pair<ArcManifest, uint32_t>> games;
  std::map<std::string, int> s{{"lang", 0}, {"lang_set", 0}, {"tz", zones::kUtc}, {"tz_set", 0}, {"volume", 7}, {"bright", 3}, {"theme", 0}};
  std::string last, msg, saved = getenv("ARCLET_SIM_SAVED") ? getenv("ARCLET_SIM_SAVED") : "ardubreakout";

  SimHost() {
    const char *dir = getenv("ARCLET_SIM_GAMES");
    if (const char *l = getenv("ARCLET_SIM_LANG")) s["lang"] = atoi(l), s["lang_set"] = 1;
    if (const char *l = getenv("ARCLET_SIM_LAST")) last = l;
    u.current = "0.1.0";
    if (getenv("ARCLET_SIM_STORE") && !strcmp(getenv("ARCLET_SIM_STORE"), "cached"))
      st.state = StoreInfo::READY, st.cached = true, st.date = "2026-12-01", fillStore();
    if (!getenv("ARCLET_SIM_WIFI") || strcmp(getenv("ARCLET_SIM_WIFI"), "off"))
      n.state = NetInfo::CONNECTED, n.ssid = "Home", n.ip = "192.168.1.42", n.saved = true;
    if (!dir || !*dir) return;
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
  // Pretend network: ARCLET_SIM_WIFI=off starts disconnected; ARCLET_SIM_UPDATE=none
  // finds no update. Things change over frames, as on the console.
  uint32_t frame = 0, net_at = 0, upd_at = 0, pad_at = 0;
  PadInfo pd{true};  // a pretend gamepad: pairing finds one after a second
  NetInfo n;
  UpdateInfo u;
  std::string join_pass;
  bool has_update = !getenv("ARCLET_SIM_UPDATE") || strcmp(getenv("ARCLET_SIM_UPDATE"), "none");
  // Pretend store: a catalog arrives 50 frames after a refresh, a game downloads in 60.
  StoreInfo st;
  uint32_t store_at = 0, job_at = 0, target_page = 1;
  StoreGame storeGame(const char *id, const char *en, const char *uk, const char *ver, uint32_t vnum, uint32_t size,
                      const char *genre, const char *den, const char *duk) {
    StoreGame g;
    const bool ua = s["lang"] == ARC_LANG_UK;
    g.id = id, g.title = ua ? uk : en, g.author = "Arclet", g.genre = genre, g.license = "MIT";
    g.description = ua ? duk : den, g.version = ver, g.version_num = vnum, g.size = size;
    for (auto &x : games)
      if (g.id == x.first.id) g.state = x.first.game_version < vnum ? StoreGame::UPDATE : StoreGame::INSTALLED;
    const char *older = getenv("ARCLET_SIM_UPDATE_GAME");
    if (older && g.id == older) g.state = StoreGame::UPDATE;
    for (auto &x : installed)
      if (g.id == x) g.state = StoreGame::INSTALLED;
    return g;
  }
  std::vector<std::string> installed;
  void fillStore() {
    st.games = {
        storeGame("ardubreakout", "ArduBreakout", "ArduBreakout", "0.1.0", 0x000100, 20400, "arcade",
                  "Break every brick with the ball.", "Розбий м'ячем усі цеглини."),
        storeGame("snake", "Snake", "Змійка", "0.1.0", 0x000100, 5100, "arcade", "Eat, grow, do not bite your tail.",
                  "Їж, рости і не кусай свій хвіст."),
        storeGame("racer-s3", "Night racer", "Нічні перегони", "0.1.0", 0x000100, 48000, "racing",
                  "Needs the analog sticks of Arclet H1.", "Потрібні аналогові стіки Arclet H1."),
    };
    st.games.back().missing = s["lang"] == ARC_LANG_UK ? "стіки" : "sticks";
    st.games[0].icon_base64 = "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADExMTExMTExMTExMTExMTE8PDw8PDw8PDw8PDw8PDw8Pj4+Pj4+Pj4+Pj4+Pj4+Pg5OTk5OTk5OTk5OTk5OTk5AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAP//AAAAAAAAAAAAAAAAAP////8AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAASUlJSUlJSUlJSUlJSUkAAAAAAAAAAAAAAAAAAAAAAA==";
    st.games[1].icon_base64 = "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADk5OTkAAAAAAAAAAAAAAAA5AAA5AAAAAAAAAAAAAAAAOQAAOTk5OQAAAAAAAAAAADkAAAAAADkAAAAAAAAAAAA5OTk5AAA5AAAAAAAAAAAAAAAAAAAAOQAAAAAAAAAAAAAAxMQAADkAAAAAAAAAAAAAxMTExAA5AAAAAAAAAAAAAADExAAAOQAAAAAAAAAAAAAAAAAAADkAAAAAAAAAAAA5OTk5OTk5AAAAAAAAAAAAOQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA==";
    st.games[2].icon_base64 = "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA+PgAAAAAAAAAAAAAAAAAAPj4AAAAAAAAAAAAAAAAAAD4+AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAxMTExAAAAAAAAAAAAADExMTExMTExAAAAAAAAAAAxP//xMT//8QAAAAAAAAAAMTExMTExMTEAAAAAAAAAAAAAMTExMQAAAAAAAAAAAAAAAAA+PgAAAAAAAAAAAAAAAAAAPj4AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA==";
    if (getenv("ARCLET_SIM_STORE_PAGED")) {
      st.page = target_page;
      st.pages = 2;
      if (target_page == 1) st.games.erase(st.games.begin() + 1, st.games.end());
      else st.games.erase(st.games.begin());
    }
    StoreGame app = storeGame("store", "Store", "Магазин", "0.1.0", 0x000100, 14000, "system", "The Arclet Store.",
                              "Магазин Arclet.");
    app.system = true;
    st.games.push_back(app);
  }
  // ARCLET_SIM_STORE_APP=installed: the Store app is there already.
  bool appInstalled(const std::string &id) override {
    if (id == "store" && getenv("ARCLET_SIM_STORE_APP") && !strcmp(getenv("ARCLET_SIM_STORE_APP"), "installed")) return true;
    for (auto &x : installed)
      if (x == id) return true;
    return false;
  }

  // The built-in apps; ARCLET_SIM_BROKEN=<id>: this one does not start.
  bool hasApp(const std::string &id) override {
    for (const char *app : {"settings", "games", "players", "arclet-id", "friends", "chat"})
      if (id == app) return true;
    return appInstalled(id);
  }
  bool canRun(const std::string &id) override {
    const char *broken = getenv("ARCLET_SIM_BROKEN");
    return hasApp(id) && !(broken && id == broken);
  }

  uint32_t navigation() override {
    frame++;
    tick();
    return g_sys->input->pressed();
  }
  void tick() {
    if (pd.pairing && frame - pad_at > 60) pd.pairing = false, pd.connecting = true;
    if (pd.connecting && frame - pad_at > 90) {
      pd.connecting = false, pd.connected = pd.paired = true, pd.name = "Xbox Wireless Controller";
      printf("[launcher] gamepad connected\n");
    }
    const uint32_t t = frame - net_at;
    if (n.scanning && t > 45) {
      n.scanning = false;
      n.networks = {{"Home", -48, false}, {"Cafe Lviv", -63, true}, {"TP-Link_5G", -71, false}, {"Neighbours", -84, false}};
    }
    if (n.state == NetInfo::CONNECTING && t > 40) {
      if (join_pass == "wrong" || getenv("ARCLET_SIM_JOIN")) n.state = NetInfo::FAILED;
      else n.state = NetInfo::CONNECTED, n.ip = "192.168.1.42", n.saved = true;
    }
    const uint32_t k = frame - upd_at;
    if (u.state == UpdateInfo::CHECKING && k > 40) {
      u.state = has_update ? UpdateInfo::AVAILABLE : UpdateInfo::UP_TO_DATE;
      u.version = "0.2.0";
      u.changes = s["lang"] == ARC_LANG_UK ? "Нові ігри у сітці, швидше меню." : "New game grid, faster menus.";
    }
    if (u.state == UpdateInfo::DOWNLOADING) {
      u.progress = int(k);
      if (k >= 100) u.state = UpdateInfo::RESTARTING, upd_at = frame;
    }
    if (u.state == UpdateInfo::RESTARTING && k == 40) printf("[launcher] restart into 0.2.0\n");
    const char *store_mode = getenv("ARCLET_SIM_STORE");
    const bool store_stalled = store_mode && !strcmp(store_mode, "stalled");
    if (st.state == StoreInfo::LOADING && frame - store_at > 50 && !store_stalled) {
      st.state = StoreInfo::READY, st.cached = false, st.date = "2026-12-12";
      fillStore();
    }
    if (st.job == StoreInfo::JOB_DOWNLOADING) {
      st.progress = int((frame - job_at) * 100 / 60);
      if (st.progress >= 100) {
        st.progress = 100, st.job = StoreInfo::JOB_DONE;
        installed.push_back(st.job_id);
        fillStore();
        printf("[launcher] store installed %s\n", st.job_id.c_str());
      }
    }
  }
  PadInfo pad() override { return pd; }
  void padPair() override {
    pd.pairing = true, pd.connected = false, pad_at = frame;
    printf("[launcher] gamepad pairing\n");
  }
  void padCancel() override { pd.pairing = false; }
  void padForget() override {
    pd = PadInfo{true};
    printf("[launcher] gamepad forget\n");
  }
  NetInfo net() override { return n; }
  void netScan() override {
    n.scanning = true;
    net_at = frame;
    printf("[launcher] wifi scan\n");
  }
  void netJoin(const std::string &ssid, const std::string &pass) override {
    n.state = NetInfo::CONNECTING;
    n.ssid = ssid;
    join_pass = pass;
    net_at = frame;
    printf("[launcher] wifi join '%s' password '%s'\n", ssid.c_str(), pass.c_str());
  }
  void netForget() override {
    n = NetInfo{};
    printf("[launcher] wifi forget\n");
  }
  UpdateInfo update() override { return u; }
  StoreInfo store() override { return st; }
  void storePage(uint32_t page) override {
    if (!page) {
      if (getenv("ARCLET_SIM_STORE_PAGED")) { st.games.clear(); printf("[launcher] released Store page\n"); }
      return;
    }
    target_page = page;
    if (getenv("ARCLET_SIM_STORE_PAGED")) printf("[launcher] requested Store page %u\n", unsigned(page));
    storeRefresh();
  }
  void storeRefresh() override {
    st.state = StoreInfo::LOADING;
    store_at = frame;
    printf("[launcher] store refresh\n");
  }
  void storeInstall(const std::string &id) override {
    st.job = StoreInfo::JOB_DOWNLOADING, st.job_id = id, st.progress = 0;
    job_at = frame;
    printf("[launcher] store install %s\n", id.c_str());
  }
  int gamesStoragePolicy() override {
    auto it = s.find("game_storage");
    if (it != s.end()) return it->second;
    const char *setting = getenv("ARCLET_SIM_GAME_STORAGE");
    if (setting && !strcmp(setting, "ask")) return ARC_GAME_STORAGE_ASK;
    if (setting && !strcmp(setting, "sd")) return ARC_GAME_STORAGE_SD;
    if (setting && !strcmp(setting, "conflict")) return ARC_GAME_STORAGE_FLASH | ARC_GAME_STORAGE_CONFLICT;
    return defaultCard(volumes::Games) ? ARC_GAME_STORAGE_SD : ARC_GAME_STORAGE_FLASH;
  }
  bool setGamesStoragePolicy(uint32_t value) override {
    if (value > ARC_GAME_STORAGE_ASK) return false;
    s["game_storage"] = int(value);
    printf("[launcher] game storage policy %u\n", unsigned(value));
    return true;
  }
  uint32_t storeGameTargets(const std::string &) override {
    const uint32_t flash = getenv("ARCLET_SIM_GAME_FLASH_FULL") ? ARC_INSTALL_TARGET_FULL : ARC_INSTALL_TARGET_READY;
    const uint32_t sd = getenv("ARCLET_SIM_GAME_SD_MISSING") ? ARC_INSTALL_TARGET_UNMOUNTED : ARC_INSTALL_TARGET_READY;
    return flash | (sd << 8);
  }
  bool storeInstallTo(const std::string &id, uint32_t dest) override {
    if (dest > ARC_GAME_STORAGE_SD ||
        (storeGameTargets(id) >> (8 * dest) & 255) != ARC_INSTALL_TARGET_READY) return false;
    printf("[launcher] store destination %s %s (policy %d)\n", id.c_str(),
           dest == ARC_GAME_STORAGE_SD ? "SD" : "Flash", gamesStoragePolicy());
    storeInstall(id);
    return true;
  }
  void updateCheck() override {
    u.state = UpdateInfo::CHECKING;
    upd_at = frame;
    printf("[launcher] update check\n");
  }
  void updateInstall() override {
    u.state = UpdateInfo::DOWNLOADING;
    u.progress = 0;
    upd_at = frame;
    printf("[launcher] update install %s\n", u.version.c_str());
  }
  int gameCount() override { return int(games.size()); }
  uint32_t library_revision = 0;
  uint32_t gamesRevision() override { return library_revision; }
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
    const char *java_game = getenv("ARCLET_SIM_JAVA_GAME");
    if (java_game && e.id == java_game) e.runtime = ARC_GAME_RUNTIME_JAVA_ME;
    // Pretend this is an Arduboy-class device: six buttons.
    const uint32_t lack = m.buttons_required & ~uint32_t(ARC_BTN_CORE);
    if (lack) e.missing = "buttons";
    return e;
  }
  bool deleteGame(const std::string &id) override {
    for (size_t i = 0; i < games.size(); i++)
      if (id == games[i].first.id) games.erase(games.begin() + long(i));
    printf("[launcher] delete game %s\n", id.c_str());
    ++library_revision;
    return true;
  }
  bool deleteSaves(const std::string &id) override {
    printf("[launcher] delete saves of %s\n", id.c_str());
    if (id == saved) saved.clear();
    ++library_revision;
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
  // ARCLET_SIM_DEV=1: developer mode is on, with two games and a driver.
  DevInfo dev = getenv("ARCLET_SIM_DEV") ? DevInfo{true, false, 2, 1, 98304} : DevInfo{};
  bool developer() override { return dev.on; }
  DevInfo devInfo() override { return dev; }
  bool setDeveloper(bool on) override {
    printf("[launcher] developer mode %s\n", on ? "on" : "off");
    dev = {}, dev.on = on;
    return true;
  }
  void factoryReset() override {
    s = {{"lang", 0}, {"lang_set", 0}, {"tz", zones::kUtc}, {"tz_set", 0}, {"volume", 7}, {"bright", 3}, {"theme", 0}};
    last.clear();
    printf("[launcher] factory reset\n");
  }
  std::map<std::string, bool> onCard;
  bool defaultCard(volumes::Type type) override { return s["sd" + std::to_string(type)]; }
  bool setDefaultCard(volumes::Type type, bool card) override {
    s["sd" + std::to_string(type)] = card;
    printf("[launcher] default %d SD=%d\n", int(type), int(card));
    return true;
  }
  std::vector<volumes::Item> files(volumes::Type type) override {
    std::vector<volumes::Item> items;
    if (type == volumes::Saves) {
      if (!saved.empty()) items.push_back({saved, saved, saved + ".sav", 312, onCard[saved + ".sav"]});
    } else {
      for (auto &[m, size] : games) {
        if ((m.kind == ARC_KIND_SYSTEM) != (type == volumes::Apps)) continue;
        auto path = std::string(m.id) + ".arc";
        items.push_back({m.id, m.title_en, path, size, onCard[path]});
      }
    }
    return items;
  }
  bool changeFile(volumes::Type type, const volumes::Item &item, bool move) override {
    if (!move) return type == volumes::Saves ? deleteSaves(item.id) : deleteGame(item.id);
    onCard[item.path] = !item.card;
    printf("[launcher] moved %s SD=%d\n", item.path.c_str(), int(!item.card));
    return true;
  }
  SystemInfo info() override {
    SystemInfo i;
    i.version = "0.1.0 (simulator)";
    i.board = "Desktop simulator";
    i.chip = "host";
    i.storage_used = 12 * 1024, i.storage_total = 960 * 1024;
    i.card_used = 40 * 1024, i.card_total = 8ULL << 30;
    i.ram_free = 180 * 1024;
    ArcDisplayInfo panel{};
    g_sys->display->info(&panel);
    i.color = panel.panel == ARC_PANEL_COLOR;
    return i;
  }
  int battery() override { return 87; }
  int64_t unixTime() override {
    // A repeatable clock for screenshots and headless runs.
    return n.state == NetInfo::CONNECTED ? 1797338040 + g_sys->core->millis() / 1000 : 0;
  }
};
}  // namespace arclet::launcher::sim
