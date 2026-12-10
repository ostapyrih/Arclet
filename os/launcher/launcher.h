// Launcher (spec 6.1, Phase 3): the system menu. Portable: it draws with the same
// SystemApi as games and reaches the rest of the system only through LauncherHost,
// so the firmware and the desktop simulator run the same code.
#pragma once
#include <stdint.h>

#include <string>

#include <arclet/system_api.h>

namespace arclet::launcher {

struct GameEntry {
  std::string id, title, author;  // title already in the UI language
  uint32_t version = 0;           // major << 16 | minor << 8 | patch
  uint32_t size = 0, save_bytes = 0;
  bool builtin = false;
  std::string missing;            // empty = playable here; else what this device lacks ("buttons X, Y")
};

struct SystemInfo {
  std::string version, board, chip;
  uint32_t storage_used = 0, storage_total = 0;  // bytes
  uint32_t games_used = 0, games_total = 0;
  uint32_t ram_free = 0;
  bool color = false;  // colour display: theme setting is shown
};

class LauncherHost {
 public:
  virtual ~LauncherHost() = default;
  // Input: this frame's navigation events as ARC_BTN_UP/DOWN/LEFT/RIGHT/A/B.
  // One-button boards map tap / hold / long hold onto DOWN / A / B themselves.
  virtual uint32_t navigation() = 0;
  virtual bool oneButton() = 0;
  virtual float holdProgress() = 0;  // 0..1 while a one-button hold is on its way to "back"

  virtual int gameCount() = 0;
  virtual GameEntry game(int i) = 0;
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
  virtual std::string lastGame() = 0;
  virtual void factoryReset() = 0;

  virtual SystemInfo info() = 0;
  virtual int battery() = 0;  // -1 = unknown
};

// Shows the menu until the player picks a game; returns its id.
std::string run(const SystemApi *sys, LauncherHost &host);

// One frame of plain text (no input): "connect a gamepad" and the like.
void showText(const SystemApi *sys, LauncherHost &host, const char *title, const char *text);

const char *uiText(int lang, int id);  // launcher strings for the kernel (Str ids from strings.h)

}  // namespace arclet::launcher
