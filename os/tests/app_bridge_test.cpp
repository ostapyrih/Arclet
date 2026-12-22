// The border between a system app's task and the kernel's main task, with two real threads:
// the kernel's host is only ever called from the main one, a read shows the app's own last
// request, and nothing hangs when the app is being closed.
#include "kernel/app_bridge.h"

#include <assert.h>
#include <stdio.h>

#include <atomic>
#include <chrono>
#include <thread>

using namespace arclet;
using namespace arclet::sysapp;
using launcher::NetInfo;
using launcher::StoreGame;
using launcher::StoreInfo;

namespace arclet::launcher {
int localMinutes(int64_t t, int language) { return t <= 0 ? -1 : int(t / 60 % 1440) + language; }
}

namespace {
std::atomic<bool> closing{false};
uint32_t now() {
  return uint32_t(std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now().time_since_epoch()).count());
}
void nap() { std::this_thread::sleep_for(std::chrono::milliseconds(1)); }

struct Host : launcher::LauncherHost {
  std::thread::id owner = std::this_thread::get_id();
  int calls = 0, page = 0, installs = 0, scans = 0, releases = 0, browses = 0;
  uint64_t generation = 0;
  std::string joined, password, detail;
  void mine() { assert(std::this_thread::get_id() == owner); ++calls; }

  uint32_t navigation() override { assert(false); return 0; }
  int gameCount() override { mine(); return 0; }
  launcher::GameEntry game(int) override { mine(); return {}; }
  bool deleteGame(const std::string &) override { assert(false); return false; }
  bool deleteSaves(const std::string &) override { assert(false); return false; }
  std::string message() override { assert(false); return ""; }
  void clearMessage() override { assert(false); }
  int setting(const char *) override { mine(); return 1; }
  std::vector<std::string> log;
  void note(const std::string &s) { mine(); log.push_back(s); }
  void setSetting(const char *key, int value) override { note(std::string(key) + std::to_string(value)); }
  int themeCount() override { return 5; }
  const char *themeName(int) override { return ""; }
  std::string lastGame() override { return ""; }
  void factoryReset() override { note("reset"); }
  bool setDeveloper(bool on) override { note(on ? "dev+" : "dev-"); return true; }
  void padPair() override { note("pair"); }
  void updateInstall() override { note("install"); }
  bool setDefaultCard(volumes::Type type, bool card) override { note("default" + std::to_string(type) + (card ? "+" : "-")); return card; }
  int gamePolicy = ARC_GAME_STORAGE_ASK;
  int gamesStoragePolicy() override { mine(); return gamePolicy; }
  bool setGamesStoragePolicy(uint32_t value) override {
    note("policy" + std::to_string(value));
    gamePolicy = int(value);
    return true;
  }
  uint32_t storeGameTargets(const std::string &id) override {
    note("targets" + id);
    return id == "game" ? (ARC_INSTALL_TARGET_READY | ARC_INSTALL_TARGET_UNMOUNTED << 8) : 0;
  }
  bool storeInstallTo(const std::string &id, uint32_t target) override {
    note("destination" + id + std::to_string(target));
    return true;
  }
  bool formatCard() override { note("format"); return true; }
  std::vector<volumes::Item> files(volumes::Type type) override {
    mine();
    if (type != volumes::Saves) return {};
    return {{"a", "A", "/a.sav", 10, false}, {"b", "B", "/b.sav", 20, true}};
  }
  bool changeFile(volumes::Type type, const volumes::Item &item, bool move) override {
    assert(type == volumes::Saves);
    note((move ? "move" : "delete") + item.path);
    return item.id == "b";
  }
  bool linked = true;
  int polls = 0;
  identity::Request asked{identity::Op::Me};
  bool idLinked() override { mine(); return linked; }
  bool idSubmit(const identity::Request &q) override { mine(); asked = q; polls = 0; return true; }
  bool idTake(identity::Reply &r) override {
    mine();
    if (++polls < 5) return false;
    r.status = 200, r.owner = true, r.value = asked.action == "rename" ? asked.text : "Old";
    return true;
  }
  void idAbandon() override { note("abandon"); }
  launcher::SystemInfo info() override { return {}; }
  int battery() override { mine(); return 140; }
  int64_t unixTime() override { mine(); return 3600; }
  NetInfo::State netState() override { mine(); return joined.empty() ? NetInfo::OFF : NetInfo::CONNECTED; }
  NetInfo net() override {
    mine();
    NetInfo n;
    n.ssid = joined;
    n.scanning = scans > 0;
    return n;
  }
  void netScan() override { mine(); ++scans; }
  void netJoin(const std::string &ssid, const std::string &pass) override { mine(); joined = ssid, password = pass; }
  void netForget() override { mine(); joined.clear(); }
  void storePage(uint32_t p) override {
    mine();
    page = int(p);
    ++generation;
    if (!p) ++releases;
  }
  StoreInfo storeBrowse(uint64_t known) override {
    mine();
    ++browses;
    StoreInfo s;
    s.state = StoreInfo::READY;
    s.page = uint32_t(page);
    s.page_generation = generation;
    if (known == generation) return s;
    StoreGame app, game;
    app.system = true;
    game.id = "page" + std::to_string(page);
    s.games = {app, game};
    return s;
  }
  void storeDetail(const std::string &id) override { mine(); detail = id; }
  int storeDetailStatus(StoreGame &g) override { mine(); g.id = detail; return detail == "lost" ? -1 : 1; }
  void storeInstall(const std::string &id) override { mine(); assert(id == "page7" || id == "late"); ++installs; }
};

AppBridge::Env env() {
  AppBridge::Env e;
  e.millis = now, e.pause = nap, e.closing = [] { return closing.load(); };
  e.refresh_ms = 5;
  return e;
}

// Runs `app` as the app's task while this thread serves it like runner::run does.
template <class App>
void together(AppBridge &bridge, Host &host, uint32_t permissions, App app) {
  closing = false;
  bridge.open(host, permissions);
  std::atomic<bool> done{false};
  std::thread task([&] { app(); done = true; });
  while (!done) bridge.service(), std::this_thread::sleep_for(std::chrono::microseconds(300));
  task.join();
  bridge.close();
}
}  // namespace

// A host with a library, players and an Arclet Network that can be busy.
struct FullHost : Host {
  std::vector<launcher::GameEntry> library;
  Profiles players;
  std::atomic<uint32_t> linked_slots{0}, online{1};  // the kernel's thread reads them at any time
  int busy = 0, submits = 0;
  bool takes = true;
  std::string password;
  identity::Reply reply;
  FullHost() {
    for (int i = 0; i < 20; ++i) library.emplace_back().id = "game" + std::to_string(i);
    players.names[1] = "Olena", players.count = 2;
    linked = false;
    reply.status = 200;
  }
  int gameCount() override { return int(library.size()); }
  launcher::GameEntry game(int i) override { return library[size_t(i)]; }
  std::vector<uint8_t> gameIcon(const std::string &id) override { return std::vector<uint8_t>(id == "game1" ? 256 : 7); }
  uint32_t gamesRevision() override { return 100 - uint32_t(library.size()); }
  bool deleteGame(const std::string &id) override {
    note("delete " + id);
    library.erase(library.begin());
    return true;
  }
  bool deleteSaves(const std::string &id) override { note("saves " + id); return true; }
  Profiles *profiles() override { return &players; }
  bool saveName(int slot, const std::string &name) override { note("name" + std::to_string(slot) + name); return true; }
  void selectPlayer(int slot) override { note("select" + std::to_string(slot)); players.active = slot; }
  bool playerLinked(int slot) override { return linked_slots >> slot & 1; }
  bool idLinked() override { return playerLinked(players.active); }
  bool checkLink() override { return idLinked(); }
  bool erasePlayer() override { note("erase" + std::to_string(players.active)); return true; }
  std::vector<Achievement> achievements() override { return std::vector<Achievement>(3); }
  NetInfo::State netState() override { return online ? NetInfo::CONNECTED : NetInfo::OFF; }
  bool idSubmit(const identity::Request &q) override {
    ++submits;
    if (busy && busy--) return false;
    asked.op = q.op, asked.action = q.action, asked.nick = q.nick, asked.ticket = q.ticket, asked.job = q.job;
    password = q.password;
    return online;
  }
  bool idTake(identity::Reply &r) override {
    if (!takes) return false;
    r = reply;
    return true;
  }
};

std::unique_ptr<identity::Request> question(identity::Op op, const char *action = "", const char *nick = "") {
  auto q = std::make_unique<identity::Request>(op);
  q->action = action, q->nick = nick;
  return q;
}

// Asks and waits like ui::ask(); the status, or -1 = refused.
int answer(AppBridge &bridge, std::unique_ptr<identity::Request> q) {
  if (!bridge.ask(std::move(q))) return -1;
  while (bridge.answer()->state == ARC_ID_WAITING) nap();
  assert(bridge.answer()->state == ARC_ID_DONE);
  return bridge.answer()->reply.status;
}

void libraryAndPlayers(AppBridge &bridge) {
  using Id = identity::Op;
  FullHost host;
  host.linked_slots = 1;  // the first player's name comes from Arclet ID
  together(bridge, host, ARC_PERM_GAMES | ARC_PERM_PLAYERS, [&] {
    assert(bridge.library()->count == 20);
    assert(!bridge.games());
    assert(bridge.call(Op::GamesLoad, 15) && bridge.games()->list.size() == 5 && bridge.games()->first == 15);
    assert(bridge.call(Op::GamesLoad, 0) && bridge.games()->list.size() == ARC_GAMES_PAGE);
    assert(bridge.games()->list[1].icon.size() == 256 && bridge.games()->list[0].icon.empty());
    const auto revision = bridge.library()->revision;
    for (const char *id : {"settings", "", "game99"})  // only games, never an app
      assert(!bridge.call(Op::GameDelete, 0, false, id) && !bridge.call(Op::GameErase, 0, false, id));
    assert(bridge.call(Op::GameErase, 0, false, "game3") && bridge.call(Op::GameDelete, 0, false, "game0"));
    assert(bridge.library()->count == 19 && bridge.library()->revision != revision);

    const auto players = bridge.players();
    assert(players->linked == 1 && players->attached && players->profiles.names[1] == "Olena");
    assert(!bridge.call(Op::PlayerRename, 0, false, "Mine"));  // Arclet ID's name
    assert(!bridge.call(Op::PlayerErase));                     // not while the server knows it
    assert(answer(bridge, question(Id::Detach)) == 200);
    assert(!bridge.players()->attached && bridge.call(Op::PlayerErase));
    assert(!bridge.call(Op::PlayerSelect, 2) && !bridge.call(Op::PlayerSelect, 9));
    assert(bridge.call(Op::PlayerSelect, 1) && bridge.call(Op::PlayerRename, 0, false, "Olha"));
    for (const char *name : {"", " a", "thirteen char", "Player 1"}) assert(!bridge.call(Op::PlayerRename, 0, false, name));
    assert(bridge.players()->profiles.names[1] == "Olha");
    assert(bridge.call(Op::PlayerAdd, 0, false, "Third") && bridge.call(Op::PlayerAdd, 0, false, "Fourth"));
    assert(!bridge.call(Op::PlayerAdd, 0, false, "Fifth") && bridge.players()->profiles.count == 4);
    assert(bridge.call(Op::AwardsLoad) && bridge.awards()->size() == 3);
    // An account's own questions are not this app's.
    assert(answer(bridge, question(Id::Me)) == -1 && answer(bridge, question(Id::Social, "contacts")) == -1);
  });
  const std::vector<std::string> wanted = {"saves game3", "delete game0", "erase0", "select1", "name1Olha",
                                           "name2Third", "select2", "name3Fourth", "select3"};
  assert(host.log == wanted);
  std::puts("bridge: the library and players, and whose name Arclet ID keeps");
}

void network(AppBridge &bridge) {
  using Id = identity::Op;
  FullHost host;
  together(bridge, host, ARC_PERM_ACCOUNT | ARC_PERM_SOCIAL, [&] {
    assert(bridge.answer()->state == ARC_ID_IDLE && !bridge.answer()->linked);
    for (Id op : {Id::Me, Id::Pending, Id::Logout}) assert(answer(bridge, question(op)) == 401);
    assert(!host.submits);  // nobody is signed in: not a question for the server
    for (Id op : {Id::Lobby, Id::Package, Id::Sync, Id::ConsoleName, Id::Links, Id::Detach})
      assert(answer(bridge, question(op)) == -1);  // the kernel's own, or another app's
    assert(answer(bridge, question(Id::Poll)) == -1 && answer(bridge, question(Id::Finish)) == -1);

    // The ticket of a sign-in in the browser stays in the kernel.
    host.reply.ticket = "secret-ticket", host.reply.code = "0123-ABCD";
    assert(answer(bridge, question(Id::Start)) == 200);
    assert(bridge.answer()->reply.ticket.empty() && bridge.answer()->reply.code == "0123-ABCD");
    host.reply = {}, host.reply.status = 200;
    assert(answer(bridge, question(Id::Poll)) == 200 && host.asked.ticket == "secret-ticket");
    assert(answer(bridge, question(Id::Finish)) == -1);  // nobody confirmed it yet
    host.reply.nick = "Olena";
    assert(answer(bridge, question(Id::Poll)) == 200);
    assert(answer(bridge, question(Id::Finish, "", "Mallory")) == 200 && host.asked.nick == "Olena");
    assert(answer(bridge, question(Id::Poll)) == -1);  // used up

    // A busy network task is asked again; without a network the answer comes at once.
    host.busy = 3;
    auto login = question(Id::Login, "", "Olena");
    login->password = "a password longer than the short string";
    assert(answer(bridge, std::move(login)) == 200 && host.password.size() == 39);
    host.online = 0;
    assert(answer(bridge, question(Id::Login, "", "Olena")) == 0);
    host.online = 1, host.linked_slots = 1;

    assert(answer(bridge, question(Id::Accept)) == -1);  // no request of the Store was shown
    host.reply.job = 42;
    assert(answer(bridge, question(Id::Pending)) == 200 && answer(bridge, question(Id::Accept)) == 200);
    assert(host.asked.job == 42 && answer(bridge, question(Id::Reject)) == -1);

    assert(answer(bridge, question(Id::Social, "contacts")) == 200);
    for (const char *action : {"", "play", "playEnd", "consoleInstall", "invite"})
      assert(answer(bridge, question(Id::Social, action, "Olena")) == -1);

    host.takes = false;
    assert(bridge.ask(question(Id::Me)) && !bridge.ask(question(Id::Me)));  // one at a time
  });
  assert(host.log.back() == "abandon");
  std::puts("bridge: questions to Arclet Network, with the ticket and the rules in the kernel");

  // Nothing of an abandoned question is left for the next app.
  host.takes = true;
  together(bridge, host, ARC_PERM_SOCIAL, [&] {
    assert(bridge.answer()->state == ARC_ID_IDLE && bridge.answer()->reply.nick.empty());
    assert(answer(bridge, question(Id::Poll)) == -1 && answer(bridge, question(Id::Login)) == -1);
    assert(answer(bridge, question(Id::Social, "contacts")) == 200);
  });
  together(bridge, host, ARC_PERM_LAUNCH, [&] {
    for (int op = int(Op::GamesLoad); op <= int(Op::IdAsk); ++op) assert(!bridge.call(Op(op), 0));
    assert(!bridge.answer() && bridge.players()->profiles.names[1].empty() && !bridge.library()->count);
  });
  std::puts("bridge: and nothing without the permission for it");
}

int main() {
  AppBridge bridge(env());
  libraryAndPlayers(bridge);
  network(bridge);
  {
    Host host;
    together(bridge, host, ARC_PERM_STORE | ARC_PERM_WIFI, [&] {
      const auto s = bridge.state();
      assert(s.battery == 100 && s.wifi == ARC_WIFI_OFF && s.language == 1 && s.clock == 61);
      for (uint32_t page = 1; page <= 200; ++page) {  // each read shows the page just asked for
        assert(bridge.post(Op::StorePage, "", "", page));
        const auto store = bridge.store();
        assert(store.info.page == page && store.info.games.empty());
        assert(store.games->size() == 1 && store.games->front().id == "page" + std::to_string(page));
      }
      assert(bridge.post(Op::StorePage, "", "", 7));
      const auto held = bridge.store();
      const auto again = bridge.store();
      assert(held.games == again.games);  // the list is shared, not copied
      assert(bridge.post(Op::StoreDetail, "page7"));
      const auto detail = bridge.store();
      assert(detail.detail_status == 1 && detail.detail->id == "page7");
      assert(bridge.post(Op::StoreDetail, "lost"));
      assert(bridge.store().detail_status == -1 && !bridge.store().detail);
      assert(bridge.post(Op::StoreInstall, "page7"));
      assert(bridge.post(Op::StorePage, "", "", 0));
      assert(held.games->front().id == "page7");  // what the app holds outlives the kernel's copy
      assert(bridge.post(Op::WifiScan) && bridge.net()->scanning);
      assert(bridge.post(Op::WifiJoin, "Home", "a password longer than the short string"));
      assert(bridge.net()->ssid == "Home");
      for (int i = 0; i < 100; ++i) assert(bridge.post(Op::WifiScan));  // longer than the queue
    });
    assert(host.installs == 1 && host.scans == 101 && host.password == "a password longer than the short string");
    assert(host.releases == 2 && host.page == 0);
  }
  std::puts("bridge: requests run on the main task in order, reads follow them, lists are shared");
  {
    Host host;
    together(bridge, host, ARC_PERM_LAUNCH, [&] {
      for (Op op : {Op::StorePage, Op::StoreDetail, Op::StoreInstall, Op::WifiScan, Op::WifiJoin, Op::WifiForget})
        assert(!bridge.post(op, "x", "y", 1));
      assert(bridge.net()->ssid.empty() && !bridge.store().games);
      assert(bridge.state().battery == 100);
    });
    assert(!host.page && !host.installs && !host.scans && !host.browses && !host.releases);
  }
  std::puts("bridge: without a permission nothing reaches the kernel");
  {
    Host host;
    const uint32_t all = ARC_PERM_SETTINGS | ARC_PERM_GAMEPAD | ARC_PERM_UPDATE | ARC_PERM_STORAGE | ARC_PERM_RESET;
    together(bridge, host, all, [&] {
      // Out of range is refused by the kernel, whatever the app sends.
      assert(bridge.call(Op::SetVolume, 10) && !bridge.call(Op::SetVolume, 11) && !bridge.call(Op::SetVolume, uint32_t(-1)));
      assert(!bridge.call(Op::SetBrightness, 0) && !bridge.call(Op::SetTheme, 5) && !bridge.call(Op::SetLanguage, 2));
      assert(bridge.prefs()->themes == 5);
      assert(!bridge.call(Op::FileMove, 0));  // no list yet
      assert(bridge.call(Op::FileList, volumes::Saves));
      const auto files = bridge.files();
      assert(files->size() == 2);
      assert(!bridge.call(Op::FileMove, 0) && bridge.call(Op::FileDelete, 1) && !bridge.call(Op::FileMove, 2));
      assert(!bridge.call(Op::FileList, 9) && !bridge.call(Op::DefaultCard, 3, true));
      assert(bridge.call(Op::DefaultCard, 1, true) && !bridge.call(Op::DefaultCard, 1, false));
      assert(bridge.post(Op::PadPair) && bridge.post(Op::UpdateInstall) && bridge.call(Op::CardFormat));
      assert(bridge.name()->state == ARC_NAME_IDLE);
      for (const char *name : {"", "New"}) {
        assert(bridge.post(*name ? Op::NameChange : Op::NameAsk, name));
        assert(bridge.name()->state == ARC_NAME_WAITING);
        while (bridge.name()->state == ARC_NAME_WAITING) nap();
        assert(bridge.name()->status == 200 && bridge.name()->owner && bridge.name()->name == (*name ? "New" : "Old"));
      }
      assert(bridge.call(Op::DevMode, 0, true) && bridge.call(Op::DevMode, 0, false));
      assert(bridge.call(Op::FactoryReset));
      assert(bridge.post(Op::NameAsk));  // and the app ends before the answer
    });
    const std::vector<std::string> wanted = {"volume10", "move/a.sav", "delete/b.sav", "default1+", "default1-",
                                             "pair", "install", "format", "dev+", "dev-", "reset", "abandon"};
    assert(host.log == wanted);
  }
  {
    Host host;
    together(bridge, host, ARC_PERM_STORE, [&] {
      assert(bridge.gamePolicy() == ARC_GAME_STORAGE_ASK);
      assert(!bridge.call(Op::SetGamePolicy, ARC_GAME_STORAGE_SD));
      assert(bridge.call(Op::StoreGameTargets, 0, false, "game") ==
          (ARC_INSTALL_TARGET_READY | ARC_INSTALL_TARGET_UNMOUNTED << 8));
      assert(!bridge.call(Op::StoreInstallTo, ARC_GAME_STORAGE_ASK, false, "game"));
      assert(bridge.call(Op::StoreInstallTo, ARC_GAME_STORAGE_FLASH, false, "game"));
      assert(bridge.gamePolicy() == ARC_GAME_STORAGE_ASK);
    });
    assert(host.log == (std::vector<std::string>{"targetsgame", "destinationgame0"}));
    Host settings;
    together(bridge, settings, ARC_PERM_STORAGE, [&] {
      assert(bridge.gamePolicy() == ARC_GAME_STORAGE_ASK);
      assert(!bridge.call(Op::SetGamePolicy, 255));
      assert(bridge.call(Op::SetGamePolicy, ARC_GAME_STORAGE_SD));
      assert(!bridge.call(Op::StoreInstallTo, ARC_GAME_STORAGE_FLASH, false, "game"));
      assert(bridge.gamePolicy() == ARC_GAME_STORAGE_SD);
    });
    assert(settings.log == (std::vector<std::string>{"policy1"}));
    puts("bridge: game storage is read-only for Store, mutable for Settings, and placement stays per-job");
  }
  std::puts("bridge: settings, files, the console's name and reset, checked by the kernel");
  {
    Host host;
    together(bridge, host, ARC_PERM_STORE | ARC_PERM_LAUNCH | ARC_PERM_WIFI | ARC_PERM_JAVA, [&] {
      for (int op = int(Op::SetLanguage); op <= int(Op::FactoryReset); ++op) assert(!bridge.call(Op(op), 1));
      assert(!bridge.prefs()->themes && bridge.info()->name.empty() && !bridge.files());
    });
    assert(host.log.empty());
  }
  std::puts("bridge: an app without Settings permissions gets none of it");
  {
    // The main task stopped serving (HOME, closing): a waiting app comes back at once, and
    // what it had asked for is still done when the app is gone.
    Host host;
    closing = false;
    bridge.open(host, ARC_PERM_STORE);
    std::thread task([&] {
      assert(bridge.post(Op::StoreInstall, "late"));
      bridge.store();
      assert(closing);  // it waited for the kernel, and only HOME ended that
      for (int i = 0; i < 7; ++i) assert(bridge.post(Op::StorePage, "", "", 1));
      assert(!bridge.post(Op::StorePage, "", "", 1));  // full, and nobody to wait for
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    closing = true;
    task.join();
    bridge.close();
    assert(host.installs == 1 && host.releases == 1);
    bridge.service();  // closed: no host, no work
  }
  std::puts("bridge: closing never waits, and drops no request");
}
