// Launcher (spec 6.1, Phase 3): the system menu. Portable: it draws with the same
// ArcSys as games and reaches the rest of the system only through LauncherHost,
// so the firmware and the desktop simulator run the same code.
#pragma once
#include <stdint.h>

#include <string>
#include <vector>

#include <arclet/system_api.h>
#include "profiles.h"
#include "identity.h"
#include "storage_types.h"
#include "system/system_app.h"

namespace arclet::launcher {

struct GameEntry {
  std::string id, title, author;  // title already in the UI language
  std::string icon_base64;        // optional: base64-encoded 16x16 RGB332 icon for the game tile
  uint32_t version = 0;           // major << 16 | minor << 8 | patch
  uint32_t size = 0, save_bytes = 0;
  bool builtin = false;
  uint32_t runtime = ARC_GAME_RUNTIME_NATIVE;
  std::string missing;            // empty = playable here; else what this device lacks ("buttons X, Y")
};

struct SystemInfo {
  std::string version, board, chip;
  uint32_t storage_used = 0, storage_total = 0;  // bytes
  uint64_t card_used = 0, card_total = 0;
  uint32_t ram_free = 0;
  uint32_t psram_free = 0, psram_total = 0;
  bool color = false;  // colour display: theme setting is shown
  bool storage_pending = false;  // the first capacity snapshot is still loading
};

struct WifiNet {
  std::string ssid;
  int rssi = 0;  // dBm
  bool open = false;
};

struct NetInfo {
  enum State { OFF, CONNECTING, CONNECTED, FAILED } state = OFF;
  std::string ssid, ip;
  bool saved = false;     // a network is remembered
  bool scanning = false;
  std::vector<WifiNet> networks;  // the last search, strongest first
};

struct UpdateInfo {
  enum State { IDLE, CHECKING, UP_TO_DATE, AVAILABLE, DOWNLOADING, RESTARTING, FAILED } state = IDLE;
  std::string current;          // this system's version
  std::string version, changes;  // the release found; changes in the UI language
  std::string error;
  int progress = 0;  // DOWNLOADING: 0..100
};

struct StoreGame {
  std::string id, title, author, genre, description, license;  // in the UI language
  std::string version;
  std::string icon_base64;  // optional: base64-encoded 16x16 RGB332 icon
  uint32_t version_num = 0, size = 0;
  enum State { GET, INSTALLED, UPDATE } state = GET;
  std::string missing;  // empty = playable here; else what this console lacks
  bool system = false;  // a system app (the Store itself), not listed with the games
  bool driver = false;  // a driver (Store > Drivers), not listed with the games
};

struct StoreInfo {
  enum State { EMPTY, LOADING, READY, FAILED } state = EMPTY;
  bool cached = false;  // the list was not refreshed online since boot
  std::string date, error;
  std::vector<StoreGame> games;
  uint32_t page = 1, pages = 1;
  uint64_t page_generation = 0; // zero means the host did not opt into stable snapshots
  enum Job { JOB_NONE, JOB_DOWNLOADING, JOB_DONE, JOB_FAILED } job = JOB_NONE;
  std::string job_id, job_error;
  int progress = 0;  // DOWNLOADING: 0..100
};

struct CompanionDownload {
  bool active = false;
  std::string title;
  int progress = -1;  // -1 while waiting for the download, otherwise 0..100
};

// Bluetooth gamepads (spec 6.3).
struct PadInfo {
  bool supported = false;  // this console has Bluetooth
  bool pairing = false, connecting = false, connected = false;
  bool paired = false;  // a gamepad is remembered
  std::string name;     // the connected one
};

// Local minutes since midnight for the status bar (UTC, or Kyiv time for Ukrainian);
// -1 before the clock is set.
int localMinutes(int64_t unix_time, int language);

// Developer mode (PLAN Phase 15), and what turning it off would erase.
struct DevInfo {
  bool on = false;
  bool fixed = false;  // this firmware is always in the mode
  int games = 0, drivers = 0;
  uint64_t bytes = 0;  // packages and the active player's saves
};

class LauncherHost {
 public:
  virtual ~LauncherHost() = default;
  // Input: this frame's presses of ARC_BTN_UP/DOWN/LEFT/RIGHT/A/B.
  virtual uint32_t navigation() = 0;

  virtual int gameCount() = 0;
  virtual GameEntry game(int i) = 0;
  virtual std::vector<uint8_t> gameIcon(const std::string &) { return {}; }
  virtual GameEntry gameById(const std::string &id) {
    const int count = gameCount();
    for (int i = 0; i < count; ++i) {
      auto entry = game(i);
      if (entry.id == id) return entry;
    }
    return {};
  }
  virtual uint32_t gamesRevision() { return 0; }  // changes when the library was read again
  virtual bool deleteGame(const std::string &id) = 0;
  virtual bool deleteSaves(const std::string &id) = 0;
  // A notice for the player (a game crashed, could not load...); shown once, then cleared.
  virtual std::string message() = 0;
  virtual void clearMessage() = 0;
  // Dev aid: a game picked from outside (the serial console). Non-empty = leave the menu.
  virtual std::string launchRequest() { return ""; }

  // Settings (applied and stored by the host when changed).
  virtual int setting(const char *key) = 0;  // lang, lang_set, volume, bright, theme
  virtual void setSetting(const char *key, int value) = 0;
  virtual int themeCount() = 0;
  virtual const char *themeName(int i) = 0;
  virtual std::string consoleName() { return "Arclet"; }
  // Only the launcher, between games, may change the active player.
  virtual int unread() { return 0; }
  virtual bool idLinked() { return false; }
  virtual bool playerLinked(int slot) { return profiles() && slot == profiles()->active && idLinked(); }
  virtual CompanionDownload companion() { return {}; }
  virtual bool idSubmit(const identity::Request &) { return false; }
  virtual bool idTake(identity::Reply &) { return false; }
  virtual void idAbandon() {}  // nobody will take the answer
  virtual Profiles *profiles() { return nullptr; }
  virtual bool saveName(int, const std::string &) { return false; }
  virtual void selectPlayer(int) {}
  virtual bool checkLink() { return idLinked(); }
  virtual bool canErasePlayer() { return true; }
  virtual bool erasePlayer() { return false; }
  virtual std::vector<Achievement> achievements() { return {}; }
  virtual std::string lastGame() = 0;
  virtual bool developer() { return false; }  // cheap: the status bar asks every frame
  virtual DevInfo devInfo() { return {}; }
  virtual bool setDeveloper(bool) { return false; }  // off erases the developer's games
  virtual void factoryReset() = 0;

  // Wi-Fi and system updates (spec 7.3, 8.1). Work happens in the background; the
  // launcher reads the state every frame.
  virtual NetInfo net() { return {}; }
  virtual NetInfo::State netState() { return net().state; }
  virtual void netScan() {}
  virtual void netJoin(const std::string &ssid, const std::string &pass) { (void)ssid, (void)pass; }
  virtual void netForget() {}
  virtual UpdateInfo update() { return {}; }
  virtual void updateCheck() {}
  virtual void updateInstall() {}  // the console restarts when it is done

  // store (spec 7.1)
  virtual StoreInfo store() { return {}; }
  virtual void storeRefresh() {}
  virtual StoreInfo storeBrowse(uint64_t) { return store(); }
  virtual void storePage(uint32_t page) { if (page) storeRefresh(); }
  virtual void storeDetail(const std::string &) {}
  virtual int storeDetailStatus(StoreGame &) { return -2; }  // old simulator / no detail support
  virtual void storeInstall(const std::string &id) { (void)id; }
  virtual int gamesStoragePolicy() { return -1; }
  virtual bool setGamesStoragePolicy(uint32_t) { return false; }
  virtual uint32_t storeGameTargets(const std::string &) { return 0; }
  virtual bool storeInstallTo(const std::string &, uint32_t) { return false; }
  // Is this system app (the Store, "store") installed?
  virtual bool appInstalled(const std::string &id) { (void)id; return false; }
  // A built-in or installed app, and whether it is worth starting: it did not fail since boot.
  virtual bool hasApp(const std::string &id) { return appInstalled(id); }
  virtual bool canRun(const std::string &id) { return hasApp(id); }

  // Gamepads: pairing looks for a minute; the console reconnects a paired one by itself.
  virtual PadInfo pad() { return {}; }
  virtual void padPair() {}
  virtual void padCancel() {}
  virtual void padForget() {}

  virtual bool defaultCard(volumes::Type) { return false; }
  virtual bool setDefaultCard(volumes::Type, bool) { return false; }
  virtual std::vector<volumes::Item> files(volumes::Type) { return {}; }
  virtual bool changeFile(volumes::Type, const volumes::Item &, bool /*move*/) { return false; }

  virtual bool offerCardFormat() { return false; }
  virtual bool canFormatCard() { return false; }
  virtual bool formatCard() { return false; }
  // The internal storage holds another firmware's data and cannot be used until formatted.
  virtual bool offerStorageFormat() { return false; }
  virtual bool formatStorage() { return false; }
  virtual void refreshStorageInfo() {}
  virtual SystemInfo info() = 0;
  virtual int battery() = 0;  // -1 = unknown
  virtual bool externalPower() { return false; }  // USB power connected: draw the charging mark
  virtual uint8_t powerStatus() { return externalPower() ? ARC_POWER_CONNECTED : ARC_POWER_NONE_OR_UNKNOWN; }
  virtual int64_t unixTime() { return 0; }  // UTC seconds; 0 before clock sync
  virtual int clock() { return localMinutes(unixTime(), setting("lang")); }
};

// Shows the menu until the player picks a game; returns its id.
std::string run(const ArcSys *sys, LauncherHost &host);

// After engine::beginGame(): the launcher's canvas, for showText() outside the menu.
void beginText(const ArcSys *sys, LauncherHost &host);
// One frame of plain text (no input): "connect a gamepad" and the like.
void showBoot(const ArcSys *sys);
void showText(const ArcSys *sys, LauncherHost &host, const char *title, const char *text);
// Before a game first goes online (spec 7.4): "X wants to reach: hosts". True = allowed.
bool confirmTest(const std::string &,const std::string &);
void testDownloadFailed(const std::string &game, int status);
int chooseCloud(const ArcSys *, LauncherHost &, const std::string &, const std::string &);
// Called between UI sessions, before loading a game. Owns and tears down a temporary canvas.
bool askOnline(const ArcSys *sys, LauncherHost &host, const std::string &title, const std::string &hosts);

const char *uiText(int lang, int id);

bool prepareJavaRuntime(const ArcSys *sys, LauncherHost &host);

}  // namespace arclet::launcher
