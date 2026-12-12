// HAL storage on ESP32: two LittleFS volumes ("storage" at /fs, "games" at /games,
// esp_littlefs over VFS) and settings in NVS (namespace "arclet").
#include <dirent.h>
#include <esp_littlefs.h>
#include <nvs.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <string>

#include "hal/hal.h"
#include "hal/storage.h"

namespace arclet::hal {

namespace {
class LfsVolume : public Fs {
 public:
  LfsVolume(const char *base, const char *label) : base_(base), label_(label) {}
  bool begin() {
    esp_vfs_littlefs_conf_t c = {};
    c.base_path = base_;
    c.partition_label = label_;
    c.format_if_mount_failed = true;  // a new board (or a broken partition) gets an empty file system
    mounted_ = esp_vfs_littlefs_register(&c) == ESP_OK;
    return mounted_;
  }
  bool mounted() override { return mounted_; }
  bool exists(const char *path) override {
    struct stat st;
    return mounted_ && stat(full(path).c_str(), &st) == 0;
  }
  bool read(const char *path, std::vector<uint8_t> &out) override {
    if (!mounted_) return false;
    FILE *f = fopen(full(path).c_str(), "rb");
    if (!f) return false;
    struct stat st;
    bool ok = fstat(fileno(f), &st) == 0;
    if (ok) {
      out.resize(size_t(st.st_size));
      ok = fread(out.data(), 1, out.size(), f) == out.size();
    }
    fclose(f);
    return ok;
  }
  int32_t readAt(const char *path, uint32_t offset, void *buf, uint32_t size) override {
    if (!mounted_) return -1;
    FILE *f = fopen(full(path).c_str(), "rb");
    if (!f) return -1;
    int32_t n = 0;
    struct stat st;
    if (fstat(fileno(f), &st) == 0 && offset < uint32_t(st.st_size) && fseek(f, long(offset), SEEK_SET) == 0)
      n = int32_t(fread(buf, 1, size, f));
    fclose(f);
    return n;
  }
  bool writeAtomic(const char *path, const void *data, size_t len) override {
    if (!mounted_) return false;
    const std::string dst = full(path), tmp = dst + ".tmp";
    FILE *f = fopen(tmp.c_str(), "wb");
    bool ok = f && fwrite(data, 1, len, f) == len;
    if (f) ok = fclose(f) == 0 && ok;
    // littlefs rename replaces the old file atomically: power loss leaves old or new.
    return ok && rename(tmp.c_str(), dst.c_str()) == 0;
  }
  FILE *openStage(const char *path) override {
    return mounted_ ? fopen(full(path).c_str(), "w+b") : nullptr;
  }
  FILE *openRead(const char *path) override {
    return mounted_ ? fopen(full(path).c_str(), "rb") : nullptr;
  }
  bool writeStreamAtomic(const char *path, size_t len, Source source, void *ctx) override {
    if (!mounted_) return false;
    const std::string dst = full(path), tmp = dst + ".tmp";
    FILE *f = fopen(tmp.c_str(), "wb");
    if (!f) return false;
    bool ok = true;
    uint8_t buf[kFileStreamChunk];
    while (len && ok) {
      const size_t n = std::min(len, sizeof buf);
      ok = source(ctx, buf, n) && fwrite(buf, 1, n, f) == n;
      len -= n;
    }
    ok = fclose(f) == 0 && ok;
    if (ok && rename(tmp.c_str(), dst.c_str()) == 0) return true;
    unlink(tmp.c_str());
    return false;
  }
  bool remove(const char *path) override { return mounted_ && unlink(full(path).c_str()) == 0; }
  bool renameFile(const char *from, const char *to) override {
    return mounted_ && rename(full(from).c_str(), full(to).c_str()) == 0;
  }
  void mkdir(const char *path) override {
    if (mounted_) ::mkdir(full(path).c_str(), 0775);
  }
  std::vector<Entry> list(const char *dir) override {
    std::vector<Entry> v;
    if (!mounted_) return v;
    const std::string d = full(dir);
    DIR *h = opendir(d.c_str());
    if (!h) return v;
    while (dirent *e = readdir(h)) {
      if (e->d_type == DT_DIR) continue;
      struct stat st;
      const std::string p = d + (d.back() == '/' ? "" : "/") + e->d_name;
      if (stat(p.c_str(), &st) == 0 && !S_ISDIR(st.st_mode)) v.push_back({e->d_name, uint32_t(st.st_size)});
    }
    closedir(h);
    return v;
  }
  uint32_t usedBytes() override { return info(false); }
  uint32_t totalBytes() override { return info(true); }

 private:
  const char *base_, *label_;
  bool mounted_ = false;
  std::string full(const char *path) const { return std::string(base_) + (path[0] == '/' ? "" : "/") + path; }
  uint32_t info(bool total) {
    size_t t = 0, u = 0;
    if (!mounted_ || esp_littlefs_info(label_, &t, &u) != ESP_OK) return 0;
    return uint32_t(total ? t : u);
  }
};

LfsVolume g_storage("/fs", "storage");
LfsVolume g_games("/games", "games");

nvs_handle_t prefs() {
  static nvs_handle_t h = 0;
  static bool open = false;
  if (!open) open = nvs_open("arclet", NVS_READWRITE, &h) == ESP_OK;
  return open ? h : 0;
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

// The same NVS types the settings always had: int32 and string.
namespace kv {
int32_t getInt(const char *key, int32_t fallback) {
  int32_t v;
  return prefs() && nvs_get_i32(prefs(), key, &v) == ESP_OK ? v : fallback;
}
void setInt(const char *key, int32_t v) {
  if (!prefs() || getInt(key, v ^ 1) == v) return;
  nvs_set_i32(prefs(), key, v);
  nvs_commit(prefs());
}
std::string getStr(const char *key, const char *fallback) {
  size_t n = 0;
  if (!prefs() || nvs_get_str(prefs(), key, nullptr, &n) != ESP_OK || !n) return fallback;
  std::string s(n, '\0');
  if (nvs_get_str(prefs(), key, s.data(), &n) != ESP_OK) return fallback;
  s.resize(n - 1);  // without the terminating zero
  return s;
}
void setStr(const char *key, const char *v) {
  if (!prefs() || getStr(key, "\x01") == v) return;
  nvs_set_str(prefs(), key, v);
  nvs_commit(prefs());
}
void clearAll() {
  if (!prefs()) return;
  nvs_erase_all(prefs());
  nvs_commit(prefs());
}
}  // namespace kv

}  // namespace arclet::hal
