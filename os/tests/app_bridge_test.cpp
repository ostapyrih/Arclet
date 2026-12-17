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
  void setSetting(const char *, int) override { assert(false); }
  int themeCount() override { return 0; }
  const char *themeName(int) override { return ""; }
  std::string lastGame() override { return ""; }
  void factoryReset() override { assert(false); }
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

int main() {
  AppBridge bridge(env());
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
      assert(bridge.post(Op::WifiScan) && bridge.net().scanning);
      assert(bridge.post(Op::WifiJoin, "Home", "a password longer than the short string"));
      assert(bridge.net().ssid == "Home");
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
      assert(bridge.net().ssid.empty() && !bridge.store().games);
      assert(bridge.state().battery == 100);
    });
    assert(!host.page && !host.installs && !host.scans && !host.browses && !host.releases);
  }
  std::puts("bridge: without a permission nothing reaches the kernel");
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
