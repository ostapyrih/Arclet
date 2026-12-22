#include "kernel/devmode.h"

#include "hal/hal.h"
#include "hal/storage.h"
#include "kernel/online.h"
#include "kernel/saves.h"
#include "kernel/settings.h"

namespace arclet::devmode {

namespace {
constexpr const char *kKey = "dev_mode";
enum State { Off = 0, On = 1, Cleaning = 2 };
int state() { return hal::kv::getInt(kKey, Off); }

// ",a,dev.b,c," without the developer's games.
bool dropFromList(std::string &list) {
  bool changed = false;
  for (size_t at; (at = list.find(std::string(",") + kPrefix)) != std::string::npos;) {
    const size_t end = list.find(',', at + 1);
    list.erase(at, end == std::string::npos ? std::string::npos : end - at);
    changed = true;
  }
  return changed;
}
}  // namespace

bool on() { return kAlways || state() == On; }

bool erase() {
  auto &fs = hal::fsStorage();
  if (!fs.mounted()) return false;
  bool ok = true;
  for (const auto &e : fs.list(kDir)) {
    const auto dot = e.name.rfind('.');
    if (dot != std::string::npos) online::eraseContent(libraryId(e.name.substr(0, dot)).c_str());
    ok &= fs.remove((std::string(kDir) + "/" + e.name).c_str());
  }
  ok &= saves::eraseStartingWith(kPrefix);
  auto &values = settings::get();
  bool changed = dropFromList(values.net_allowed);
  if (owns(values.last_game.c_str())) values.last_game.clear(), changed = true;
  if (changed) settings::save();
  for (int slot = 0; slot < Profiles::limit; ++slot) {
    const auto key = Profiles::key("last", slot);
    if (owns(hal::kv::getStr(key.c_str(), "").c_str())) hal::kv::setStr(key.c_str(), "");
  }
  return ok;
}

bool enable() {
  if (on()) return true;
  if (state() == Cleaning && !erase()) return false;
  hal::kv::setInt(kKey, On);
  return state() == On;
}

bool disable() {
  if (kAlways) return false;
  hal::kv::setInt(kKey, Cleaning);  // first: a power cut from here on ends in begin()
  if (state() != Cleaning || !erase()) return false;
  hal::kv::setInt(kKey, Off);
  return state() == Off;
}

void begin() {
  if (!kAlways && state() == Cleaning) hal::log("[dev] clean-up %s\n", disable() ? "finished" : "failed");
}

}  // namespace arclet::devmode
