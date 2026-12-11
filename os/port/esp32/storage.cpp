// HAL storage on ESP32: two LittleFS volumes ("storage", "games") and NVS settings.
#include <Arduino.h>
#include <LittleFS.h>
#include <Preferences.h>

#include "hal/hal.h"
#include "hal/storage.h"

namespace arclet::hal {

namespace {
class LfsVolume : public Fs {
 public:
  LfsVolume(fs::LittleFSFS &fs, const char *base, const char *label) : fs_(fs), base_(base), label_(label) {}
  bool begin() {
    // formatOnFail: a new board (or a broken partition) gets an empty file system.
    mounted_ = fs_.begin(true, base_, 4, label_);
    return mounted_;
  }
  bool mounted() override { return mounted_; }
  bool exists(const char *path) override { return mounted_ && fs_.exists(path); }
  bool read(const char *path, std::vector<uint8_t> &out) override {
    if (!mounted_) return false;
    File f = fs_.open(path, "r");
    if (!f) return false;
    out.resize(f.size());
    const bool ok = f.read(out.data(), out.size()) == out.size();
    f.close();
    return ok;
  }
  int32_t readAt(const char *path, uint32_t offset, void *buf, uint32_t size) override {
    if (!mounted_) return -1;
    File f = fs_.open(path, "r");
    if (!f) return -1;
    int32_t n = 0;
    if (offset < f.size() && f.seek(offset)) n = int32_t(f.read(static_cast<uint8_t *>(buf), size));
    f.close();
    return n;
  }
  bool writeAtomic(const char *path, const void *data, size_t len) override {
    if (!mounted_) return false;
    std::string tmp = std::string(path) + ".tmp";
    File f = fs_.open(tmp.c_str(), "w");
    bool ok = f && f.write(static_cast<const uint8_t *>(data), len) == len;
    if (f) f.close();
    // littlefs rename replaces the old file atomically: power loss leaves old or new.
    return ok && fs_.rename(tmp.c_str(), path);
  }
  bool remove(const char *path) override { return mounted_ && fs_.remove(path); }
  void mkdir(const char *path) override {
    if (mounted_) fs_.mkdir(path);
  }
  std::vector<Entry> list(const char *dir) override {
    std::vector<Entry> v;
    if (!mounted_) return v;
    File d = fs_.open(dir);
    if (!d) return v;
    for (File f = d.openNextFile(); f; f = d.openNextFile())
      if (!f.isDirectory()) v.push_back({f.name(), uint32_t(f.size())});
    return v;
  }
  uint32_t usedBytes() override { return mounted_ ? fs_.usedBytes() : 0; }
  uint32_t totalBytes() override { return mounted_ ? fs_.totalBytes() : 0; }

 private:
  fs::LittleFSFS &fs_;
  const char *base_, *label_;
  bool mounted_ = false;
};

fs::LittleFSFS g_games_fs;
LfsVolume g_storage(LittleFS, "/fs", "storage");
LfsVolume g_games(g_games_fs, "/games", "games");
Preferences g_prefs;
bool g_prefs_open = false;

Preferences &prefs() {
  if (!g_prefs_open) g_prefs_open = g_prefs.begin("arclet", false);
  return g_prefs;
}
}  // namespace

Fs &fsStorage() { return g_storage; }
Fs &fsGames() { return g_games; }

bool fsBegin() {
  const bool a = g_storage.begin();
  const bool b = g_games.begin();
  if (!a) hal::log("[fs] storage partition not mounted: saves are off\n");
  if (!b) hal::log("[fs] games partition not mounted: only built-in games\n");
  return a && b;
}

namespace kv {
int32_t getInt(const char *key, int32_t fallback) { return prefs().getInt(key, fallback); }
void setInt(const char *key, int32_t v) {
  if (prefs().getInt(key, v ^ 1) != v) prefs().putInt(key, v);
}
std::string getStr(const char *key, const char *fallback) {
  return prefs().isKey(key) ? std::string(prefs().getString(key, fallback).c_str()) : std::string(fallback);
}
void setStr(const char *key, const char *v) {
  if (getStr(key, "") != v) prefs().putString(key, v);
}
void clearAll() { prefs().clear(); }
}  // namespace kv

}  // namespace arclet::hal
