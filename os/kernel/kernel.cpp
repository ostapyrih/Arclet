#include "kernel/volumes.h"
#include "kernel/kernel.h"
#include <arclet/java_host.h>
#include "kernel/diagnostics.h"

#include <stdio.h>
#include <string.h>

#include <mutex>
#include <cerrno>
#include <memory>
#include <string>
#include <vector>

#include "boards/board.h"
#include "engine/api.h"
#include "engine/mixer.h"
#include "hal/hal.h"
#include "hal/net.h"
#include "hal/ota.h"
#include "hal/storage.h"
#include "kernel/caps.h"
#include "kernel/gamepad.h"
#include "kernel/input.h"
#include "kernel/j2me.h"
#include "kernel/library.h"
#include "kernel/loader/loader.h"
#include "kernel/loader/flash_module.h"
#include "kernel/loader/sha512.h"
#include "kernel/network.h"
#include "kernel/online.h"
#include "kernel/update/boot.h"
#include "kernel/update/manifest.h"
#include "kernel/runner.h"
#include "kernel/playtime.h"
#include "kernel/saves.h"
#include "kernel/settings.h"
#include "kernel/sysapp.h"
#include "launcher/launcher.h"
#include "launcher/ui_text.h"

#ifndef ARCLET_BUILD_ID
#define ARCLET_BUILD_ID "dev"
#endif

namespace arclet::kernel {

namespace {

std::string g_message;  // shown by the launcher next time it opens
std::string g_launch;   // dev console: start this game
#if ARCLET_DEV_MODE
bool g_studio_launch = false;
constexpr const char *kStudioHome = ":home";  // cannot be a manifest ID
#endif

const char *kButtonNames[16] = {"UP", "DOWN", "LEFT", "RIGHT", "A", "B", "X", "Y",
                                "L1", "R1", "L2", "R2", "START", "SELECT", "L3", "R3"};

std::string missingText(const ArcManifest &m) {
  const caps::Missing miss = caps::check(m);
  std::string s;
  auto add = [&](const char *t) {
    if (!s.empty()) s += ", ";
    s += t;
  };
  if (miss.display) add(caps::current().display_class == ARC_DISPLAY_COLOR ? "mono display" : "colour display");
  for (int b = 0; b < 16; b++)
    if (miss.buttons & (1u << b)) add(kButtonNames[b]);
  if (miss.axes) add("analog stick");
  if (miss.features & ARC_FEAT_AUDIO) add("sound");
  if (miss.features & ARC_FEAT_NET) add("Wi-Fi");
  if (miss.features & ARC_FEAT_SD) add("microSD");
  if (miss.features & ARC_FEAT_LOCAL) add("local");
  if (miss.features & ARC_FEAT_RUMBLE) add("rumble");
  return s;
}

std::string titleOf(const ArcManifest &m) {
  if (settings::get().language == ARC_LANG_UK && m.title_uk[0]) return m.title_uk;
  return m.title_en[0] ? m.title_en : m.id;
}

void devCommand(int c);

// System apps update themselves: once per fresh catalog, an installed app that the
// catalog has in a newer version is downloaded in the background.
void updateApps(const network::Status &st) {
  static const void *done_for = nullptr;
  if (!st.catalog || st.catalog_cached || st.catalog.get() == done_for || st.job == network::Job::Downloading) return;
  done_for = st.catalog.get();
  for (const store::Entry &e : st.catalog->games) {
    if (!e.system || e.id == "j2me" || e.id == "store") continue;  // These apps show updates at launch.
    const library::Game *have = library::find(e.id.c_str());
    if (!have || have->manifest.kind != ARC_KIND_SYSTEM || have->manifest.game_version >= e.version) continue;
    if (store::systemMisfit(e, caps::current().arch, update::parseVersion(network::version()))) continue;
    hal::log("[store] updating the app %s to %s\n", e.id.c_str(), e.version_text.c_str());
    network::storeInstall(e.id);
    return;  // one download at a time
  }
}

namespace cloud {
bool enqueue(int slot);
bool uploading();
void complete(const identity::Reply &result, bool samePlayer);
}
class FirmwareHost : public launcher::LauncherHost {
  std::mutex usage_mutex_, card_mutex_;
  hal::Fs::Usage storage_usage_, card_usage_;
  bool usage_running_ = false, usage_requested_ = false, usage_ready_ = false;
  bool card_offer_shown_ = false;

  static void measureStorage(void *arg) {
    auto &host = *static_cast<FirmwareHost *>(arg);
    for (;;) {
      // LittleFS walks the allocated blocks, and FAT may have to scan the card.
      // Keep both I/O and filesystem locks off the launcher task.
      const auto flash = hal::fsStorage().usage();
      std::lock_guard<std::mutex> cardLock(host.card_mutex_);
      const auto card = hal::fsCard().usage();
      std::lock_guard<std::mutex> lock(host.usage_mutex_);
      host.storage_usage_ = flash;
      host.card_usage_ = card;
      host.usage_ready_ = true;
      if (!host.usage_requested_) {
        host.usage_running_ = false;
        break;
      }
      host.usage_requested_ = false;
    }
    hal::taskDelete(nullptr);
  }

  static launcher::GameEntry gameEntry(const library::Game &g) {
    launcher::GameEntry e;
    e.id = g.id;
    e.title = titleOf(g.manifest);
    e.author = g.manifest.author;
    e.version = g.manifest.game_version;
    e.size = g.size;
    e.save_bytes = g.save_bytes;
    e.builtin = g.builtin;
    e.missing = g.incompatible ? (settings::get().language == ARC_LANG_UK ? "Перевстанови JAR" : "Reinstall JAR")
                                : missingText(g.manifest);
    return e;
  }

 public:
  uint32_t navigation() override {
    diagnostics::pollProfile();
    for (int c; (c = hal::consoleCommand()) >= 0;) devCommand(c);
    return input::navigation();  // input::update() already ran in next_frame()
  }

  int gameCount() override {
    int count = 0;
    for (const auto &g : library::games())
      if (g.manifest.kind != ARC_KIND_SYSTEM) ++count;
    return count;
  }
  launcher::GameEntry game(int i) override {
    for (const auto &g : library::games())
      if (g.manifest.kind != ARC_KIND_SYSTEM && i-- == 0) return gameEntry(g);
    return {};
  }
  std::vector<uint8_t> gameIcon(const std::string &id) override { return library::icon(id); }
  launcher::GameEntry gameById(const std::string &id) override {
    const auto *g = library::find(id.c_str());
    return g && g->manifest.kind != ARC_KIND_SYSTEM ? gameEntry(*g) : launcher::GameEntry{};
  }
  bool deleteGame(const std::string &id) override {
    if (!library::remove(id.c_str())) return false;
    online::eraseContent(id.c_str());
    online::setAllowed(id.c_str(), false);
    library::scan();
    return true;
  }
  bool deleteSaves(const std::string &id) override {
    const bool ok = saves::eraseGame(id.c_str());
    library::scan();
    return ok;
  }
  std::string message() override { return g_message; }
  void clearMessage() override { g_message.clear(); }
  std::string launchRequest() override { return g_launch; }

  int setting(const char *key) override {
    const settings::Values &v = settings::get();
    if (!strcmp(key, "lang")) return v.language;
    if (!strcmp(key, "lang_set")) return v.language_chosen;
    if (!strcmp(key, "volume")) return v.volume;
    if (!strcmp(key, "bright")) return v.brightness;
    if (!strcmp(key, "theme")) return v.theme;
    return 0;
  }
  void setSetting(const char *key, int value) override {
    settings::Values &v = settings::get();
    if (setting(key) == value) return;
    const bool volume = !strcmp(key, "volume");
    if (!strcmp(key, "lang")) v.language = value;
    else if (!strcmp(key, "lang_set")) v.language_chosen = value != 0;
    else {
      if (volume) v.volume = value;
      else if (!strcmp(key, "bright")) v.brightness = value;
      else if (!strcmp(key, "theme")) v.theme = value;
      else return;
      settings::apply();
      if (volume) engine::mixer::note(0, ARC_WAVE_SQUARE, 880, 12, 40);
    }
    hal::kv::setInt(key, value);
  }
  int themeCount() override { return settings::themeCount(); }
  const char *themeName(int i) override { return settings::theme(i).name; }
  std::string consoleName() override { return hal::kv::getStr("console_name", "Arclet"); }
  // Only called by the home carousel. Poll in the background, then reserve
  // the launcher and the single Store job while changing the library.
  unsigned generation = 0;
  std::string directInstall;
  std::unique_ptr<loader::TestGrant> testGrant;
  bool directUpdate=false;
  uint64_t testJob=0;
  struct Report { int slot; identity::Request request; };
  std::vector<Report> reports;
  void report(identity::Request q) {
    if (reports.size()<16 && idLinked()) reports.push_back({profiles()->active,std::move(q)});
  }
  int messages[Profiles::limit] = {};
  int unread() override { return messages[settings::get().players.active]; }
  launcher::CompanionDownload companion() override {
    enum Phase { Idle, Waiting, Refresh, Confirm, Download, Java, Upload, Test, ReportPending };
    static Phase phase = Idle;
    static uint32_t next = 0;
    static identity::Reply command;
    static int slot = 0;
    static Achievement sent;
    static unsigned started;
    static bool syncing;
    static std::string sentPlay;
    auto inventory = [] {
      identity::Request q(identity::Op::Sync);
      q.firmware = network::version();
      for (const auto &g : library::games()) {
        if (g.builtin || g.manifest.kind == ARC_KIND_SYSTEM ||
            g.id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-_") != std::string::npos) continue;
        if (!q.games.empty()) q.games += ",";
        q.games += "\"" + g.id + "\":" + std::to_string(g.manifest.game_version);
        q.titles.emplace_back(g.id, titleOf(g.manifest));
      }
      return q;
    };
    auto finish = [&](std::string error) -> launcher::CompanionDownload {
      if (phase == Test) {
        testGrant.reset();
        hal::fsStorage().remove("/.test.arc");
      }
      // A lost response must not reapply a command after a local change.
      auto receipt = std::to_string(command.job) + ":" + error;
      hal::kv::setStr("store_receipt", receipt.c_str());
      phase = Idle;
      next = hal::millis();
      return {};
    };
    if (phase == Idle) {
      if (int32_t(hal::millis() - next) < 0) return {};
      next = hal::millis() + 3000;
      if (!network::serviceAvailable()) return {};
      // Any linked session can deliver owner-authorized tasks. Decisions
      // always use the current profile through idSubmit instead.
      const int active = settings::get().players.active;
      slot = active;
      if (!idLinked()) for (slot = 0; slot < Profiles::limit; ++slot)
        if (!hal::kv::getStr(Profiles::key("aid_token", slot).c_str(), "").empty()) break;
      if (slot == Profiles::limit) return {};
      if (!reports.empty()) {
        auto &event=reports.front();
        if (event.slot!=active) reports.erase(reports.begin());
        else if (network::submitSync(active,event.request)) {
          reports.erase(reports.begin());
          phase=ReportPending;
          return {};
        }
      }
      static unsigned cloudBurst=0;
      if (cloudBurst < 8 && slot==active && cloud::enqueue(slot)) {
        ++cloudBurst;
        phase=Upload;
        started=generation;
        return {};
      }
      cloudBurst=0;
      auto q = inventory();
      syncing = slot == active;
      started = generation;
      if (syncing) {
        q.action = "home";
        q.cursor = strtoull(hal::kv::getStr(Profiles::key("ach_rev", slot).c_str(), "").c_str(), nullptr, 10);
        auto pending = saves::awards(true);
        sent = q.award = pending.empty() ? Achievement{} : pending.front();
        playtime::prepare(slot,q);
      }
      sentPlay = q.play ? q.play->session : std::string{};
      auto receipt = hal::kv::getStr("store_receipt", "");
      auto sep = receipt.find(':');
      if (sep != std::string::npos) {
        q.job = strtoull(receipt.c_str(), nullptr, 10);
        q.detail = receipt.substr(sep + 1);
        q.outcome = q.detail.empty() ? "done" : "failed";
      }
      if (network::submitSync(slot, std::move(q))) phase = Waiting;
      return {};
    }
    const auto st = network::status();
    auto downloading = [&](int progress = -1, const std::string &packageTitle = {}) {
      std::string title = packageTitle;
      if (title.empty() && st.catalog) {
        if (const auto *entry = st.catalog->find(command.game))
          title = settings::get().language == ARC_LANG_UK ? entry->name_uk : entry->name_en;
      }
      if (title.empty()) {
        if (const auto *installed = library::find(command.game.c_str()))
          title = titleOf(installed->manifest);
      }
      if (title == command.game) title.clear();
      return launcher::CompanionDownload{true, std::move(title), progress};
    };
    if (phase==ReportPending) {
      identity::Reply result;
      if (network::takeSync(result)) {phase=Idle;next=hal::millis();}
      return {};
    }
    if (phase==Test) {
      identity::Reply result;
      if (!network::takeSync(result)) return downloading(st.package_progress);
      if (started != generation || slot != profiles()->active)
        return finish("active profile changed during test download");
      if (result.status != 200) {
        hal::log("[test] %s download failed: status %d\n", command.game.c_str(), result.status);
        finish(result.status == 0 ? "test download interrupted"
                                  : "test download failed (status " + std::to_string(result.status) + ")");
        launcher::testDownloadFailed(command.game, result.status);
        return {};
      }
      if (!testGrant || !testGrant->valid(hal::micros64(), hal::net::unixTimeMillis()/1000)) {
        launcher::testDownloadFailed(command.game, 410);
        return finish("test expired");
      }
      testJob=command.job;
      g_launch=":test";
      phase=Idle;
      next=hal::millis();
      return {};
    }
    if (phase==Upload) {
      if (!network::takeSync(command)) return {};
      cloud::complete(command, started==generation && slot==profiles()->active);
      phase=Idle;
      next=hal::millis();
      return {};
    }
    if (phase == Waiting) {
      if (st.job == network::Job::Downloading || !network::takeSync(command)) return {};
      phase = Idle;
      next = hal::millis() + (cloud::uploading() ? 0 : 15000);
      if (started != generation) return {};
      if (syncing && slot == profiles()->active) playtime::complete(slot,command,sentPlay);
      if (command.status == 200) {
        messages[slot] = command.unread;
        if (syncing && slot == settings::get().players.active && idLinked()) {
          if (saves::acknowledge(sent, command.award) && command.next)
            hal::kv::setStr(Profiles::key("ach_rev", slot).c_str(), std::to_string(command.next).c_str());
          if (!cloud::uploading() && (sent.goal || command.next)) next = hal::millis() + 1500;
        }
      }
      if (command.status != 200 || !command.job) return {};
      const auto *installed = library::find(command.game.c_str());
      if (installed && (installed->builtin || installed->manifest.kind == ARC_KIND_SYSTEM))
        return finish("protected");
      if (command.operation=="test") {
        if (!syncing || !command.owner || slot!=profiles()->active) return finish("declined");
        auto grant = std::make_unique<loader::TestGrant>();
        const auto &auth = command.test;
        const auto err = auth ? grant->authorize(command.game, command.code, auth->permit,
            auth->serverTime, auth->requestedUs, hal::micros64(), hal::net::unixTimeMillis()/1000)
            : loader::Error::BadSignature;
        command.test.reset();
        if (err != loader::Error::None) {
          launcher::testDownloadFailed(command.game, err == loader::Error::TestExpired ? 410 : 403);
          return finish("test permit rejected");
        }
        if (!launcher::confirmTest(command.game,command.code)) return finish("declined");
        if (!grant->valid(hal::micros64(), hal::net::unixTimeMillis()/1000)) {
          launcher::testDownloadFailed(command.game, 410);
          return finish("test expired");
        }
        identity::Request q(identity::Op::Package);
        q.operation="test"; q.game=command.game; q.code=command.code; q.job=command.job;
        if (!network::submitSync(slot,std::move(q))) return finish("busy");
        testGrant = std::move(grant);
        phase=Test;
        return downloading();
      }
      if (command.operation == "import") {
        if (command.game.rfind("java-", 0) != 0 || (installed && !installed->java)) return finish("different game");
        identity::Request q(identity::Op::Package);
        q.job = command.job;
        q.game = command.game;
        q.javaIcon = std::move(command.javaIcon);
        if (!network::submitSync(slot, std::move(q))) return finish("busy");
        phase = Java;
        return downloading();
      }
      if (command.operation == "remove")
        return finish(!installed || deleteGame(command.game) ? "" : "remove failed");
      if (command.operation != "install" && command.operation != "update") return finish("unknown action");
      if (installed && installed->java) return finish("different game");
      if (!installed && command.operation == "update") return finish("not installed");
      network::storeRemoteDetail(command.game);
      phase = Refresh;
      return downloading();
    }
    if (phase == Java) {
      identity::Reply result;
      if (!network::takeSync(result)) return downloading(st.package_progress, st.package_title);
      if (result.status == 0 || result.status == 503 || result.status == 429) {
        phase = Idle;  // interrupted: leave job running for redelivery
        next = hal::millis() + 15000;
        return {};
      }
      if (result.status != 200) return finish(result.code.empty() ? "Java ME install failed" : result.code);
      library::scan();
      return finish("");
    }
    if (phase == Refresh) {
      if (st.remote_detail_loading) return downloading();
      const auto *entry = st.remote_detail && st.remote_detail->id == command.game ? st.remote_detail.get() : nullptr;
      if (!entry || entry->system) return finish("catalog unavailable");
      if (store::systemMisfit(*entry, caps::current().arch, update::parseVersion(network::version())) ||
          !missingText(store::manifestOf(*entry)).empty()) return finish("incompatible");
      auto *have = library::find(command.game.c_str());
      if (have && have->manifest.game_version >= entry->version) return finish("");
      auto &fs = volumes::target(volumes::Games, "/games/" + command.game + ".arc");
      if (!fs.mounted()) return finish("SD unavailable");
      uint64_t need = uint64_t(fs.usedBytes()) + entry->size + 8192;
      if (need > fs.totalBytes()) return finish("need:" + std::to_string(need - fs.totalBytes()));
      auto q = inventory();
      q.job = command.job;
      q.outcome = "running";
      q.detail = "download";
      if (!network::submitSync(slot, std::move(q))) return finish("busy");
      phase = Confirm;
      return downloading();
    }
    if (phase == Confirm) {
      identity::Reply confirmation;
      if (!network::takeSync(confirmation)) return downloading();
      if (confirmation.status != 200 || confirmation.job != command.job) {
        phase = Idle;  // leave the running command on the server for redelivery
        return {};
      }
      network::storeInstall(command.game);
      phase = Download;
      return downloading();
    }
    if (st.job == network::Job::Downloading) return downloading(st.job_progress);
    library::scan();
    return finish(st.job == network::Job::Installed ? "" : "install failed");
  }
  bool idLinked() override {
    auto key = Profiles::key("aid_token", settings::get().players.active);
    return !hal::kv::getStr(key.c_str(), "").empty();
  }
  bool keepUnread = false;
  identity::Op pendingIdentityOp = identity::Op::Me;
  int pendingIdentitySlot = -1;
  bool idSubmit(const identity::Request &q) override {
    const int slot = settings::get().players.active;
    if (!network::submitIdentity(slot,q)) return false;
    pendingIdentityOp = q.op;
    pendingIdentitySlot = slot;
    keepUnread = q.op == identity::Op::Lobby || q.op == identity::Op::ConsoleName;
    return true;
  }
  bool idTake(identity::Reply &r) override {
    if (!network::takeIdentity(r)) return false;
    const int slot = pendingIdentitySlot;
    pendingIdentitySlot = -1;
    if (slot < 0 || slot >= Profiles::limit) return true;
    if (!keepUnread) messages[slot] = r.unread;
    if (r.playScope == "off" || (r.status == 200 && pendingIdentityOp == identity::Op::Logout))
      playtime::forget(slot);
    return true;
  }
  Profiles *profiles() override { return &settings::get().players; }
  std::vector<Achievement> achievements() override { return saves::awards(); }
  bool checkLink() override {
    auto key = Profiles::key("aid_link", profiles()->active);
    return idLinked() || (!hal::kv::getStr("aid_device", "").empty() && hal::kv::getStr(key.c_str(), "") != "0");
  }
  bool canErasePlayer() override { return saves::canEraseProfile(); }
  bool erasePlayer() override {
    const int slot = profiles()->active;
    ++generation;
    reports.clear();
    if (!saves::eraseProfile()) return false;
    for (auto base : {"aid_token", "aid_clock", "last", "ach_rev"}) {
      auto key = Profiles::key(base, slot);
      hal::kv::setStr(key.c_str(), "");
      if (!hal::kv::getStr(key.c_str(), "").empty()) return false;
    }
    playtime::forget(slot);
    hal::kv::setStr(Profiles::key("aid_link", slot).c_str(), "0");
    messages[slot] = 0;
    if (!saveName(slot, "\x02")) return false;
    profiles()->load([](const std::string &key) { return hal::kv::getStr(key.c_str(), ""); });
    profiles()->chooseAtBoot = false;
    selectPlayer(profiles()->active);
    return true;
  }
  bool saveName(int slot, const std::string &name) override {
    if (profiles()->names[slot].empty()) hal::kv::setStr(Profiles::key("aid_link", slot).c_str(), "0");
    auto key = Profiles::key("player", slot);
    hal::kv::setStr(key.c_str(), name.c_str());
    return hal::kv::getStr(key.c_str(), "") == name;
  }
  void selectPlayer(int slot) override {
    settings::selectPlayer(slot);
    library::scan();  // refresh save sizes for this player
  }
  std::string lastGame() override { return settings::get().last_game; }
  void factoryReset() override {
    ++generation;
    saves::eraseAll();
    gamepad::forget();
    settings::factoryReset();
    library::scan();
  }

  bool preparingJava = false;  // reserve the single Store job for the launch dialog
  launcher::StoreGame storeRow(const store::Entry &e) {
      const bool uk = settings::get().language == ARC_LANG_UK;
      launcher::StoreGame g;
      g.id = e.id;
      g.system = e.system;
      g.title = uk ? e.name_uk : e.name_en;
      g.description = uk ? e.desc_uk : e.desc_en;
      g.author = e.author, g.genre = e.genre, g.license = e.license;
      g.icon_base64 = e.icon_base64;
      g.version = e.version_text, g.version_num = e.version, g.size = e.size;
      if (const library::Game *have = library::find(e.id.c_str()))
        g.state = have->manifest.game_version < e.version ? launcher::StoreGame::UPDATE : launcher::StoreGame::INSTALLED;
      const char *misfit = store::systemMisfit(e, caps::current().arch, update::parseVersion(network::version()));
      if (misfit && !strcmp(misfit, "system")) g.missing = uk ? "новіша система" : "a newer system";
      else if (misfit) g.missing = uk ? "версія для цього чипа" : "a version for this chip";
      else g.missing = missingText(store::manifestOf(e));
      return g;
  }
  launcher::StoreInfo store() override { return storeInfo(false); }
  launcher::StoreInfo storeBrowse(uint64_t known) override { return storeInfo(true, known); }
  void storePage(uint32_t page) override { network::storePage(page); }
  void storeDetail(const std::string &id) override { network::storeDetail(id); }
  int storeDetailStatus(launcher::StoreGame &out) override {
    auto st = network::status();
    if (st.detail_loading) return 0;
    if (!st.detail) return -1;
    out = storeRow(*st.detail);
    return 1;
  }
  launcher::StoreInfo storeInfo(bool browse, uint64_t known = 0) {
    const network::Status st = network::status();
    static uint32_t seen_installs = 0;
    if (st.installs != seen_installs) {  // a game arrived: the library shows it at once
      seen_installs = st.installs;
      library::scan();
      if (!directInstall.empty() && directInstall==st.job_id) {
        auto *installed=library::find(directInstall.c_str());
        if (installed && installed->manifest.kind==ARC_KIND_GAME) {
          identity::Request q(identity::Op::Social);
          q.text=directInstall;
          q.version=installed->manifest.game_version;
          q.action=directUpdate?"consoleUpdate":"consoleInstall";
          report(q);
        }
        directInstall.clear();
      }
    }
    launcher::StoreInfo o;
    o.state = launcher::StoreInfo::State(int(st.store));
    o.cached = st.catalog_cached;
    o.error = st.store_error;
    o.job = launcher::StoreInfo::Job(int(st.job));
    o.job_id = st.job_id;
    o.job_error = st.job_error;
    o.progress = st.job_progress;
    if (st.catalog && !preparingJava) updateApps(st);
    if (browse) o.page_generation = (uint64_t(st.page_epoch) << 32) | st.installs;
    const auto &selected = browse ? st.page_catalog : st.catalog;
    if (!selected) {
      if (browse && o.state == launcher::StoreInfo::READY) o.state = launcher::StoreInfo::EMPTY;
      return o;
    }
    o.date = selected->date;
    if (browse) { o.page = st.page; o.pages = st.pages; }
    if (!browse || known != o.page_generation)
      for (const auto &entry : selected->games) o.games.push_back(storeRow(entry));
    return o;
  }
  bool appInstalled(const std::string &id) override {
    const library::Game *g = library::find(id.c_str());
    return g && g->manifest.kind == ARC_KIND_SYSTEM;
  }
  void storeRefresh() override { network::storeRefresh(); }
  void storeInstall(const std::string &id) override {
    directInstall=id;
    directUpdate=library::find(id.c_str())!=nullptr;
    network::storeInstall(id);
  }

  launcher::NetInfo net() override {
    const network::Status st = network::status();
    launcher::NetInfo n;
    switch (st.wifi) {
      case network::Wifi::Off: n.state = launcher::NetInfo::OFF; break;
      case network::Wifi::Connecting: n.state = launcher::NetInfo::CONNECTING; break;
      case network::Wifi::Connected: n.state = launcher::NetInfo::CONNECTED; break;
      case network::Wifi::Failed: n.state = launcher::NetInfo::FAILED; break;
    }
    n.ssid = st.ssid;
    n.ip = st.ip;
    n.saved = st.saved;
    n.scanning = st.scanning;
    for (auto &x : st.networks) n.networks.push_back({x.ssid, x.rssi, x.open});
    return n;
  }
  launcher::NetInfo::State netState() override {
    return launcher::NetInfo::State(network::wifiState());
  }
  launcher::PadInfo pad() override {
    const gamepad::Status g = gamepad::status();
    launcher::PadInfo p;
    p.supported = g.supported;
    p.pairing = g.pairing;
    p.connecting = g.connecting;
    p.connected = g.connected;
    p.paired = g.paired;
    p.name = g.name;
    return p;
  }
  void padPair() override { gamepad::pair(); }
  void padCancel() override { gamepad::cancelPairing(); }
  void padForget() override { gamepad::forget(); }
  void netScan() override { network::scan(); }
  void netJoin(const std::string &ssid, const std::string &pass) override { network::join(ssid, pass); }
  void netForget() override { network::forget(); }
  launcher::UpdateInfo update() override {
    const network::Status st = network::status();
    launcher::UpdateInfo u;
    u.state = launcher::UpdateInfo::State(int(st.update));  // same order
    u.current = network::version();
    u.version = st.version;
    u.changes = settings::get().language == ARC_LANG_UK ? st.changes_uk : st.changes_en;
    u.error = st.error;
    u.progress = st.progress;
    return u;
  }
  void updateCheck() override { network::checkUpdate(); }
  void updateInstall() override { network::installUpdate(); }

  bool defaultCard(volumes::Type type) override { return volumes::prefersCard(type); }
  bool setDefaultCard(volumes::Type type, bool card) override { return volumes::setDefault(type, card); }
  std::vector<volumes::Item> files(volumes::Type type) override {
    std::vector<volumes::Item> result;
    if (type == volumes::Saves) {
      // Include saves of uninstalled titles. Never enumerate another player's folder.
      const auto dir = saves::directory();
      for (bool card : {false, true}) {
        for (auto &e : volumes::disk(card).list(dir.c_str())) {
          if (e.name.size() <= 4 || e.name.compare(e.name.size() - 4, 4, ".sav")) continue;
          auto id = e.name.substr(0, e.name.size() - 4);
          const auto *g = library::find(id.c_str());
          result.push_back({id, g ? titleOf(g->manifest) : id, dir + "/" + e.name, e.size, card});
        }
      }
    } else {
      library::scan();
      for (auto &g : library::games()) {
        if (g.path.empty() || (g.manifest.kind == ARC_KIND_SYSTEM) != (type == volumes::Apps)) continue;
        result.push_back({g.id, titleOf(g.manifest), g.path, g.size, g.card});
      }
    }
    return result;
  }
  bool changeFile(volumes::Type type, const volumes::Item &item, bool move) override {
    if (network::status().job == network::Job::Downloading) return false;
    if (type != volumes::Saves) {
      library::scan();
      const auto *g = library::find(item.id.c_str());
      if (!g || g->path != item.path || g->size != item.size || g->card != item.card) return false;
      if (!move) return deleteGame(item.id);
    }
    const bool ok = move ? volumes::move(item.card, item.path, item.size)
                         : volumes::remove(item.card, item.path);
    if (ok && move && type == volumes::Games) {
      if (item.path == "/games/" + item.id + ".arc") library::moveIcon(item.id, item.card);
      if (item.path == "/games/" + item.id + ".j2p") j2me_host::moveIcon(item.path, item.card);
    }
    library::scan();
    return ok;
  }

  bool offerCardFormat() override {
    if (card_offer_shown_ || hal::cardState() != hal::CardState::NeedsFormat) return false;
    card_offer_shown_ = true;
    return true;
  }
  bool canFormatCard() override { return hal::cardState() != hal::CardState::Unavailable; }
  bool formatCard() override {
    const auto st = network::status();
    if (st.job == network::Job::Downloading || st.update == network::Update::Downloading ||
        st.update == network::Update::Restarting) return false;
    // A download may hold an open staging file. Let the network task close it first.
    network::pause();
    bool ok;
    {
      std::lock_guard<std::mutex> cardLock(card_mutex_);
      ok = hal::formatCard();
      std::lock_guard<std::mutex> usageLock(usage_mutex_);
      card_usage_ = {};
    }
    library::scan();
    network::resume();
    refreshStorageInfo();
    return ok;
  }

  void refreshStorageInfo() override {
    std::lock_guard<std::mutex> lock(usage_mutex_);
    if (usage_running_) {
      usage_requested_ = true;
      return;
    }
    usage_running_ = hal::taskSpawn("storage-info", measureStorage, this, 4096, 1, hal::kCoreSystem) != nullptr;
  }
  launcher::SystemInfo info() override {
    launcher::SystemInfo s;
    s.version = std::string(network::version()) + " (" + ARCLET_BUILD_ID + ")";
    s.board = boardDesc().name;
    s.chip = hal::chipName();
    {
      std::lock_guard<std::mutex> lock(usage_mutex_);
      s.storage_used = uint32_t(storage_usage_.used);
      s.storage_total = uint32_t(storage_usage_.total);
      s.card_used = card_usage_.used;
      s.card_total = card_usage_.total;
      s.storage_pending = usage_running_ && !usage_ready_;
    }
    const hal::MemInfo memory = hal::memInfo();
    s.ram_free = memory.data_free;
    s.psram_free = memory.psram_free;
    s.psram_total = memory.psram_total;
    s.color = caps::current().display_class == ARC_DISPLAY_COLOR;
    return s;
  }
  int battery() override { return hal::batteryPercent(); }
  int64_t unixTime() override {
    return hal::net::unixTimeMillis() / 1000;
  }
} g_host;
#include "kernel/cloud.inc"

void printMemory(const char *when) {
#ifdef ARCLET_STUDIO_QEMU
  hal::runtimeMemory(when);
#endif
  const hal::MemInfo m = hal::memInfo();
  hal::log("[memory] %s: exec free %u, DRAM free %u, largest DRAM block %u\n", when, unsigned(m.exec_free),
           unsigned(m.data_free), unsigned(m.data_largest));
}

void verifyAll() {
  for (auto &g : library::games()) {
    if (g.java) continue;
    if (!g.builtin) {
      FILE *file = volumes::disk(g.card).openRead(g.path.c_str());
      if (!file) continue;
      loader::Info info;
      auto e = loader::verifyInstall(file, g.size, caps::displayModes(), info);
      fclose(file);
      hal::log("[verify] %s: %s\n", g.id.c_str(), loader::errorName(e));
      continue;
    }
    std::vector<uint8_t> buf;
    size_t size = 0;
    const uint8_t *img = library::image(g, buf, size);
    if (!img) continue;
    loader::Info info;
    const uint32_t t0 = hal::micros();
    loader::Error e = loader::verify(img, size, caps::displayModes(), info);
    hal::log("[verify] %s: %s, signer %s, %u us\n", g.id.c_str(), loader::errorName(e),
             info.signer ? info.signer : "-", unsigned(hal::micros() - t0));
    std::vector<uint8_t> copy(img, img + size);
    copy[size / 2] ^= 0x01;
    e = loader::verify(copy.data(), copy.size(), caps::displayModes(), info);
    hal::log("[verify] %s with one bit flipped: %s\n", g.id.c_str(), loader::errorName(e));
  }
}

// Reads the rest of a console line (after a command letter).
std::string consoleLine() {
  std::string s;
  for (uint32_t t0 = hal::millis(); hal::millis() - t0 < 2000;) {
    const int c = hal::consoleRead();
    if (c < 0) {
      hal::delayMs(5);
      continue;
    }
    if (c == '\n' || c == '\r') break;
    s += char(c);
  }
  return s;
}

#if ARCLET_DEV_MODE
bool startStudioGame(const std::string &id) {
  const auto *game = library::find(id.c_str());
  if (!game || game->incompatible || id == "j2me") {
    hal::log("[studio] rejected: not a runnable library ID\n");
    return false;
  }
  diagnostics::command('P');
  g_studio_launch = true;
  g_launch = id;
  hal::log("[studio] launch %s\n", id.c_str());
  return true;
}

// One acknowledged UART chunk at a time fits the console RX buffer on every board.
bool receiveStudioGame() {
  unsigned size = 0;
  if (sscanf(consoleLine().c_str(), "%u", &size) != 1 || !size) return false;
  for (const auto &game : library::games())
    if (game.java && game.path.empty()) return false;  // sole legacy copy in spare
  struct Scratch {
    hal::Fs *volume = hal::tmpAcquire();
    ~Scratch() { if (volume) hal::tmpRelease(); }
  } scratch;
  auto &fs = scratch.volume ? *scratch.volume : volumes::disk(volumes::prefersCard(volumes::Games));
  constexpr char stage[] = "/.studio-upload.tmp";
  fs.remove(stage);
  if (uint64_t(fs.usedBytes()) + size + 8192 > fs.totalBytes()) {
    hal::log("[studio] error: games volume full\n");
    return false;
  }
  FILE *file = fs.openStage(stage);
  if (!file) return false;
  uint8_t block[hal::kFileStreamChunk];
  uint32_t received = 0;
  while (received < size) {
    const size_t n = size - received < sizeof block ? size - received : sizeof block;
    hal::log("[studio] send %u %u\n", unsigned(received), unsigned(n));
    if (!hal::consoleReadExact(block, n) || fwrite(block, 1, n, file) != n) break;
    received += n;
  }
  loader::Info info;
  auto error = loader::Error::Truncated;
  if (received == size && fflush(file) == 0)
    error = loader::verifyInstall(file, size, caps::displayModes(), info);
  const bool closed = fclose(file) == 0;
  const std::string id = error == loader::Error::None ? info.manifest.id : "";
  bool ok = closed && error == loader::Error::None && !id.empty() &&
            id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-_") == std::string::npos &&
            (info.manifest.kind != ARC_KIND_SYSTEM || loader::systemTrusted(info)) && id != "j2me";
  if (ok) {
    const bool app = info.manifest.kind == ARC_KIND_SYSTEM;
    const auto path = (app ? "/apps/" : "/games/") + id + ".arc";
    auto &dest = volumes::target(app ? volumes::Apps : volumes::Games, path);
    if (&dest == &fs) ok = fs.renameFile(stage, path.c_str());
    else {
      constexpr auto incoming = "/.studio-copy.tmp";
      ok = volumes::copy(fs, stage, dest, incoming, size) && dest.renameFile(incoming, path.c_str());
      dest.remove(incoming);
      fs.remove(stage);
    }
  }
  if (!ok) {
    fs.remove(stage);
    hal::log("[studio] rejected: %s\n", error == loader::Error::None ?
             "invalid game ID, system app or file publication" : loader::errorName(error));
    return false;
  }
  library::scan();
  return startStudioGame(id);
}
#endif

// Serial dev console in the launcher. U D L R A B = press for 150 ms; 0-9 start game n;
// v = verify signatures, l = list saves, m = memory, c = capabilities,
// w = network status, @<url> = where to look for system updates (@ alone = default),
// #<url> = the store catalog (# alone = default), ? = check for a system update,
// ! = install it, $<id> = install a game from the store.
void devCommand(int c) {
#if ARCLET_DEV_MODE
  if (c == 'q') g_launch = kStudioHome;  // unwind nested launcher menus
#ifdef ARCLET_STUDIO_QEMU
  // Opt-in synthetic radio pressure for the runtime acceptance test only.
  if (c == '~') {
    static bool started = false;
    if (started) return;
    started = true;
    for (unsigned bytes : {16384u, 8192u}) {
      auto *buf = static_cast<uint8_t *>(hal::allocData(bytes));
      if (buf) memset(buf, 0, bytes);
      auto worker = [](void *p) {
        auto *data = static_cast<volatile uint8_t *>(p);
        for (;;) {
          for (int i = 0; i < 8192; i += 16) data[i] = uint8_t(hal::micros());
          hal::delayMs(10);
        }
      };
      if (!buf || !hal::taskSpawn(bytes==8192 ? "ble-test" : "tls-test", worker, buf, 2048, 2, hal::kCoreSystem)) {
        hal::log("[probe] pressure failed\n");
        return;
      }
    }
    hal::log("[probe] pressure ready\n");
  }
#endif
  if (c == 'I') startStudioGame(consoleLine());
  if (c == 'T' && !receiveStudioGame()) hal::log("[studio] upload failed\n");
#endif
  if (diagnostics::command(c)) return;
  input::consoleKey(c);
  if (c >= '0' && c <= '9' && size_t(c - '0') < library::games().size()) g_launch = library::games()[c - '0'].id;
  if (c == 'v') verifyAll();
  if (c == 'l') saves::list();
  if (c == 'm') printMemory("now");
  if (c == 's') network::scan();  // the result shows in the log and in 'w'
  if (c == 'g') gamepad::pair();     // a gamepad in pairing mode connects; 'p' shows it
  if (c == 'G') gamepad::forget();
  if (c == 'p') {
    const gamepad::Status g = gamepad::status();
    hal::log("[pad] bt %s%s, %s '%s' %s, paired %d, buttons %04x, axes %d %d %d %d\n", g.on ? "on" : "off",
             g.pairing ? " pairing" : "", g.connected ? "connected" : g.connecting ? "connecting" : "none",
             g.name.c_str(), g.layout, int(g.paired), unsigned(input::available() & BTN_GAME_MASK), gamepad::axis(0),
             gamepad::axis(1), gamepad::axis(2), gamepad::axis(3));
    gamepad::debugLog();
  }
  if (c == 'w') {
    const network::Status st = network::status();
    hal::log("[net] wifi %d '%s' %s, %u networks seen; update %d %s %s; url %s\n", int(st.wifi), st.ssid.c_str(),
             st.ip.c_str(), unsigned(st.networks.size()), int(st.update), st.version.c_str(), st.error.c_str(),
             network::updateUrl().c_str());
    hal::log("[store] state %d, page %u/%u (%u games), %s; job %d %s %d%% %s; url %s\n", int(st.store),
             unsigned(st.page), unsigned(st.pages), unsigned(st.page_catalog ? st.page_catalog->games.size() : 0),
             st.store_error.c_str(), int(st.job), st.job_id.c_str(), st.job_progress, st.job_error.c_str(),
             network::storeUrl().c_str());
  }
  if (c == '@') {
    if (network::setUpdateUrl(consoleLine())) hal::log("[update] url %s\n", network::updateUrl().c_str());
    else hal::log("[update] invalid URL; keeping %s\n", network::updateUrl().c_str());
  }
  if (c == '#') {
    network::setStoreUrl(consoleLine());
    hal::log("[store] url %s\n", network::storeUrl().c_str());
  }
  if (c == '?') network::checkUpdate();
  if (c == '!') network::installUpdate();
  if (c == '$') network::storeInstall(consoleLine());
#if ARCLET_DEV_MODE
#endif
  if (c == 'J') {
    const bool ok = j2me_host::installUsb();
    if (ok) library::scan();
    hal::log("[j2me-usb] %s\n", ok ? "installed" : "failed");
  }
  if (c == 'c') {
    const ArcCaps &k = caps::current();
    hal::log("[caps] display %s %ux%u, buttons %04x, axes %u, audio %u, arch %u, ram %u\n",
             k.display_class == ARC_DISPLAY_COLOR ? "colour" : "mono", k.display_w, k.display_h,
             unsigned(k.buttons), k.axes, k.audio, k.arch, unsigned(k.ram_free));
  }
}

int launch(const std::string &id) {
  if (id==":test" && g_host.testGrant) {
    network::pause();
    loader::Module test;
    auto &flash=hal::fsStorage();
    FILE *file=flash.openRead("/.test.arc");
    auto err=loader::loadTest(file,*g_host.testGrant,test,caps::displayModes(),
                             hal::micros64(),hal::net::unixTimeMillis()/1000);
    g_host.testGrant.reset();
    int result=-1;
    if (err==loader::Error::None) {
      result=runner::run(test);
      if (test.testExpired(hal::micros64()))
        g_message=settings::get().language == ARC_LANG_UK ? "Строк тесту минув" : "Test expired";
      loader::unload(test);
    } else g_message=loader::errorName(err);
    if (file) fclose(file);
    flash.remove("/.test.arc");
    auto receipt=std::to_string(g_host.testJob)+":"+(result<0?"test failed":"");
    hal::kv::setStr("store_receipt",receipt.c_str());
    network::resume();
    return result;
  }
  const library::Game *g = library::find(id.c_str());
  if (!g || g->incompatible) return -1;
  const std::string title = titleOf(g->manifest);
  const int lang = settings::get().language;
  if (g->manifest.kind != ARC_KIND_SYSTEM && !saves::available(id.c_str())) {
    g_message = lang == ARC_LANG_UK ? "Сховище збережень недоступне" : "Save storage unavailable";
    return -1;
  }
  if (g->manifest.kind!=ARC_KIND_SYSTEM && !cloud::before(id)) {
    g_message=lang==ARC_LANG_UK ? "Синхронізацію скасовано" : "Cloud sync interrupted";
    return -1;
  }
  // Offline games release the radio. Publish the game ID before that happens.
  auto announce = [&] {
    if (!network::serviceAvailable() || !g_host.idLinked()) return;
    identity::Request q(identity::Op::Social);
    q.action = "play";
    q.version=g->manifest.game_version;
    q.text = id;
    identity::Reply reply;
    if (g_host.idSubmit(q)) {
      while (!g_host.idTake(reply)) hal::delayMs(10);
    }
  };
  if (g->java) {  // a J2ME game on the Java machine: no radio, like any offline game
    engine::beginGame();
    g_host.preparingJava = true;
    const bool ready = launcher::prepareJavaRuntime(&engine::api(), g_host);
    g_host.preparingJava = false;
    engine::endGame();
    if (!ready) return -1;
    // Polling the Store can rescan the library and invalidate the old pointer.
    g = library::find(id.c_str());
    if (!g || !g->java || g->incompatible) return -1;
    announce();
    network::pause();
    printMemory("before java");
    settings::get().last_game = id;
    settings::save();
    playtime::begin(settings::get().players.active, id, g->manifest.game_version);
    const int code = j2me_host::run(*g);
    playtime::finish();
    hal::log("[java] game exited with code %d\n", code);
    if (code == ARC_JAVA_NO_MEMORY)
      g_message = launcher::uiText(lang, launcher::S_JAVA_NO_MEMORY);
    else if (code < 0 && !input::homeRequested())
      g_message = title + " " + launcher::uiText(lang, launcher::S_LOAD_FAILED);
    printMemory("after java");
    network::resume();
    library::scan();
    while (input::update(), input::held()) hal::delayMs(10);
    return code;
  }
  if (id == "j2me") return -1;  // this app requires an open MIDlet session
  // A game that goes online keeps the radio, once the player allowed it (spec 7.4).
  // Every other game gets the radio's RAM (spec 4.5).
  // A system app (the Store) keeps the radio and asks nothing: it uses the store's own calls.
  const bool app = g->manifest.kind == ARC_KIND_SYSTEM;
  const bool multiplayer = (g->manifest.uses & (ARC_FEAT_MATCH | ARC_FEAT_WORLD | ARC_FEAT_SESSIONS)) != 0;
  bool online_game = app || multiplayer;
  if (!app && online::wantsNet(g->manifest)) {
    const std::string hosts(g->manifest.net_hosts, strnlen(g->manifest.net_hosts, sizeof g->manifest.net_hosts));
    if (!online::allowed(id.c_str()) && launcher::askOnline(&engine::api(), g_host, title, hosts))
      online::setAllowed(id.c_str(), true);
    online_game = multiplayer || online::allowed(id.c_str());
  }
  if (!app) announce();
  if (!online_game) network::pause();
  printMemory("before load");
  loader::Module m;
  const uint32_t t0 = hal::micros();
  const size_t size = g->size;
  loader::Error err = loader::Error::Truncated;
  std::unique_ptr<FILE, decltype(&fclose)> file(nullptr, fclose);
  if (g->builtin) {
    err = loader::load(g->image, size, m, caps::displayModes());
  } else {
    file.reset(volumes::disk(g->card).openRead(g->path.c_str()));
    if (file) err = loader::loadNativeFile(file.get(), size, caps::displayModes(), m);
    if (!m.resource_file) file.reset();
  }
  const uint32_t t1 = hal::micros();
  if (err != loader::Error::None) {
    hal::log("[loader] %s: %s\n", id.c_str(), loader::errorName(err));
    const bool uk = lang == ARC_LANG_UK;
    if (err == loader::Error::NoExecMemory)
      g_message = uk ? "Бракує EXEC RAM для коду" : "Not enough EXEC RAM for code";
    else if (err == loader::Error::NoDataMemory)
      g_message = uk ? "Бракує DRAM для даних гри" : "Not enough DRAM for game data";
    else if (err == loader::Error::NoDataBlock)
      g_message = uk ? "Замалий суцільний блок DRAM" : "Contiguous DRAM block too small";
    else
      g_message = title + " " + launcher::uiText(lang, launcher::S_LOAD_FAILED) + "\n" + loader::errorName(err);
    network::resume();
    return -1;
  }
  hal::log("[loader] '%s' %u B image: text %u B @%p, data+bss %u B @%p, loaded in %u us\n", m.name,
           unsigned(size), unsigned(m.text_size), reinterpret_cast<void *>(m.textAddress()),
           unsigned(m.data_size + m.bss_size), m.data, unsigned(t1 - t0));
  if (m.release_flash) hal::log("[loader] flash XIP, %u B of mapped resources\n", unsigned(m.info.flash.resource_size));
  hal::log("[loader] v%u.%u.%u, %s\n", unsigned(m.info.manifest.game_version >> 16),
           unsigned(m.info.manifest.game_version >> 8 & 0xFF), unsigned(m.info.manifest.game_version & 0xFF),
           m.info.signer ? m.info.signer : "UNSIGNED (developer mode)");
  if (app && !loader::systemTrusted(m.info)) {
    hal::log("[loader] %s: a system app, but not signed by a key trusted for it\n", id.c_str());
    g_message = title + " " + launcher::uiText(lang, launcher::S_LOAD_FAILED) + "\nnot a trusted system app";
    loader::unload(m);
    network::resume();
    return -1;
  }
  if (!app) {  // Continue on the home screen is for games
    settings::get().last_game = id;
    settings::save();
  }
  printMemory("game loaded");
  sysapp::setActive(app);
  runner::LaunchStatus launch;
  if (!app) playtime::begin(settings::get().players.active, id, m.info.manifest.game_version);
  const int code = runner::run(m, runner::kNativeGameStackBytes, -1, &launch);
  if (!app) playtime::finish();
  if (launch.error == runner::LaunchStatus::TaskMemory)
    g_message = lang == ARC_LANG_UK ? "Недостатньо RAM для задачі або стека гри" : "Not enough RAM for the game task or stack";
  if (launch.error == runner::LaunchStatus::HeapBudget)
    g_message = lang == ARC_LANG_UK ? "Недостатньо RAM для купи гри" : "Not enough RAM for the game heap";
  runner::closeMatch();
  sysapp::setActive(false);
  const std::string next = sysapp::takeLaunch();  // "Play" in the Store
  if (!next.empty()) g_launch = next;
  loader::unload(m);
  file.reset();
  hal::log("[loader] game exited with code %d\n", code);
  printMemory("after unload");
  network::resume();
  library::scan();  // save sizes changed
  while (input::update(), input::held()) hal::delayMs(10);  // wait until HOME buttons are released
  return code;
}

// showBoot has submitted a frame. DisplayDevice has no transfer result:
// this checks driver initialization, not a successful physical panel refresh.
bool healthy() {
  bool ok = board().display != nullptr && hal::fsStorage().mounted();
  for (auto &g : library::games()) {
    if (!g.builtin) continue;
    std::vector<uint8_t> buf;
    size_t size = 0;
    const uint8_t *img = library::image(g, buf, size);
    loader::Module m;
    const loader::Error e = img ? loader::load(img, size, m, caps::displayModes()) : loader::Error::Truncated;
    if (e == loader::Error::None) loader::unload(m);
    hal::log("[update] self-check: display driver %s, files %s, '%s' loads: %s\n", board().display ? "ok" : "MISSING",
             hal::fsStorage().mounted() ? "ok" : "MISSING", g.id.c_str(), loader::errorName(e));
    ok = ok && e == loader::Error::None;
    break;
  }
  return ok;
}

}  // namespace

void setup() {
  hal::profileLoopHeap("entry");
  hal::delayMs(100);
  const BoardDesc &d = boardDesc();
  hal::log("\nArclet OS (%s) -- board %s, %s, %u KB flash\n", ARCLET_BUILD_ID, d.name, hal::chipName(),
           unsigned(hal::flashSize() / 1024));
  boardInit();
  hal::batteryBegin();
  hal::profileLoopHeap("board_display");
  if (!board().display) hal::log("[display] display did not start\n");
  input::begin();
  runner::bindEngine();
  if (board().display) launcher::showBoot(&engine::api());
  hal::profileLoopHeap("input");
  hal::fsBegin();
#if ARCLET_DEV_MODE
  for (bool sd : {false, true}) volumes::disk(sd).remove("/.studio-upload.tmp");
#endif
  hal::profileLoopHeap("filesystems");
  saves::begin();
  hal::profileLoopHeap("saves");
  settings::load();
  hal::profileLoopHeap("settings_load");
  j2me_host::adoptLegacy();
  hal::profileLoopHeap("java_legacy");
  hal::audioBegin(d.audio);
  settings::apply();
  hal::profileLoopHeap("audio_settings");
  if (const char *crashed = hal::crashTake()) {
    hal::log("[crash] '%s' crashed during the previous run; it is not started automatically\n", crashed);
    library::scan();
    const library::Game *g = library::find(crashed);
    g_message = (g ? titleOf(g->manifest) : std::string(crashed)) + " " +
                launcher::uiText(settings::get().language, launcher::S_CRASHED);
  }
  library::scan();
  hal::profileLoopHeap("library_engine");
  hal::log("[library] %u games\n", unsigned(library::games().size()));

  // Probe the loader before the radio claims memory. Do not confirm until
  // the network task is created; connection to Wi-Fi is not required.
  const auto otaState = hal::ota::state();
  const bool checksPassed = otaState != hal::ota::State::Pending || healthy();
  hal::log("Arclet %s, %s\n", network::version(), hal::ota::runningSlot());
  hal::profileLoopHeap("boot_status");
  gamepad::begin();  // before Wi-Fi: the radio's buffers then sit together, not between Wi-Fi's
  hal::profileLoopHeap("bluetooth_gamepad");
  const bool networkReady = network::begin();
  if (!networkReady) hal::log("[network] task did not start\n");
  hal::profileLoopHeap("network_task");
  sysapp::begin(g_host);
  hal::profileLoopHeap("system_apps");
  const auto boot = update::afterBoot(otaState, checksPassed && networkReady, network::version());
  const int lang = settings::get().language;
  if (boot == update::Boot::Updated) {
    char b[120];
    snprintf(b, sizeof b, launcher::uiText(lang, launcher::S_UPDATED), network::version());
    g_message = b;
  } else if (boot == update::Boot::RolledBack) {
    g_message = launcher::uiText(lang, launcher::S_ROLLED_BACK);
  } else if (boot == update::Boot::Failed) {
    g_message = launcher::uiText(lang, launcher::S_UPDATE_FAILED);
  }
  printMemory("boot");
#if ARCLET_DEV_MODE
  const ArcCaps &profile = caps::current();
  hal::log("[caps] %s: %s %ux%u, buttons %04x, axes %u, free PSRAM %u B\n",
           d.name, profile.display_class == ARC_DISPLAY_COLOR ? "colour" : "mono",
           profile.display_w, profile.display_h, unsigned(profile.buttons), profile.axes,
           unsigned(profile.psram_free));
  hal::log("[studio] ready %s\n", ARCLET_BOARD_ID);
#endif
}

void loop() {
  if (!input::anyInput()) {  // "buttons: none" and no gamepad yet (spec 6.3)
    static bool told = false;
    if (!told) {
      hal::log("[input] this board has no buttons: put a Bluetooth gamepad in pairing mode\n");
      told = true;
    }
    engine::beginGame();
    launcher::showText(&engine::api(), g_host, "Arclet",
                       launcher::uiText(settings::get().language, launcher::S_CONNECT_GAMEPAD));
    diagnostics::pollProfile();
    for (int c; (c = hal::consoleCommand()) >= 0;) devCommand(c);
    hal::delayMs(100);
    if (g_launch.empty()) return;
  } else {
    engine::beginGame();
    const std::string id = launcher::run(&engine::api(), g_host);
    if (g_launch.empty()) g_launch = id;
  }
  engine::endGame();  // frees the launcher's canvas before the game needs RAM
  const std::string id = g_launch;
  g_launch.clear();
#if ARCLET_DEV_MODE
  if (id == kStudioHome) return;
#endif
  hal::log("[launcher] start %s\n", id.c_str());
  hal::profileLoopHeap("since_boot_to_launch", true);
  const int code = launch(id);
  if (code>=0 && g_host.idLinked() && id!=":test") {
    cloud::player=settings::get().players.active;
    cloud::pending.push_back(id);
  }
#if ARCLET_DEV_MODE
  if (g_studio_launch) {
    g_studio_launch = false;
    diagnostics::command('O');
#ifdef ARCLET_STUDIO_QEMU
    hal::log("[probe] home_us=%u\n", unsigned(hal::micros() - runner::homeStart));
#endif
    hal::log("[studio] exit %d\n", code);
  }
#else
  (void)code;
#endif
  hal::profileLoopHeap("return_to_launcher");
}

}  // namespace arclet::kernel
