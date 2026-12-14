// The permanent Flash and optional FAT card use the same VFS operations.
#include <esp_vfs_fat.h>
#include <esp_ota_ops.h>
#include <driver/sdspi_host.h>
#include "hal/ota.h"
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
#include "port/esp32/sd_card.h"

namespace arclet::hal {

namespace {
class Volume : public Fs {
 public:
  explicit Volume(const char *base) : base_(base) {}
  bool begin(const esp_partition_t *part, bool scratch = false) {
    if (!part) return false;
    esp_vfs_littlefs_conf_t c = {};
    c.base_path = base_;
    c.partition = part;
    // Never auto-format an old split layout or a damaged user volume.
    c.format_if_mount_failed = scratch;
    if (!scratch) {
      uint8_t bytes[256];
      bool blank = true;
      for (size_t i = 0; blank && i < part->size; i += sizeof bytes) {
        if (esp_partition_read(part, i, bytes, sizeof bytes) != ESP_OK) return false;
        for (auto v : bytes) if (v != 0xff) { blank = false; break; }
      }
      c.format_if_mount_failed = blank;
    }
    if (esp_vfs_littlefs_register(&c) != ESP_OK) return false;
    part_ = part;
    size_t total = 0;
    if (esp_littlefs_partition_info(part, &total, nullptr) != ESP_OK || total != part->size) {
      hal::log("[fs] unexpected size, migrate the split Flash backup first\n");
      end();
      return false;
    }
    return mounted_ = true;
  }
  void end() {
    if (part_) esp_vfs_littlefs_unregister_partition(part_);
    part_ = nullptr;
    mounted_ = false;
  }
  void cardReady() {
    ::mkdir(base_, 0775);
    struct stat st;
    mounted_ = !stat(base_, &st) && S_ISDIR(st.st_mode);
    // Finish or undo interrupted FAT replacements before scanning the library.
    for (auto dir : {"/games", "/apps", "/saves", "/saves2", "/saves3", "/saves4"}) {
      for (const auto &e : list(dir)) {
        auto pos = e.name.rfind(".bak");
        if (pos == std::string::npos || pos < 5 || pos + 4 != e.name.size()) continue;
        auto ext = e.name.substr(pos - 4, 4);
        if (ext != ".sav" && ext != ".arc" && ext != ".j2p") continue;
        auto path = std::string(dir) + "/" + e.name.substr(0, pos);
        auto backup = path + ".bak";
        if (exists(path.c_str())) remove(backup.c_str());
        else renameFile(backup.c_str(), path.c_str());
      }
    }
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
    return ok && publish(tmp, dst);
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
    if (ok && publish(tmp, dst)) return true;
    unlink(tmp.c_str());
    return false;
  }
  bool remove(const char *path) override { return mounted_ && unlink(full(path).c_str()) == 0; }
  bool renameFile(const char *from, const char *to) override {
    return mounted_ && publish(full(from), full(to));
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
  uint64_t usedBytes() override { return usage().used; }
  uint64_t totalBytes() override {
    if (!mounted_) return 0;
    if (!part_) return usage().total;
    size_t total = 0;
    return esp_littlefs_partition_info(part_, &total, nullptr) == ESP_OK ? total : 0;
  }
  Usage usage() override {
    if (!mounted_) return {};
    if (!part_) {
      uint64_t total = 0, free = 0;
      if (esp_vfs_fat_info("/sd", &total, &free) != ESP_OK) return {};
      return {total - free, total};
    }
    size_t total = 0, used = 0;
    if (esp_littlefs_partition_info(part_, &total, &used) != ESP_OK) return {};
    return {used, total};
  }

 private:
  const char *base_;
  bool mounted_ = false;
  std::string full(const char *path) const { return std::string(base_) + (path[0] == '/' ? "" : "/") + path; }
  const esp_partition_t *part_ = nullptr;
  bool publish(const std::string &src, const std::string &dst) {
    if (rename(src.c_str(), dst.c_str()) == 0) return true;
    if (part_) return false;
    // FatFs cannot rename over an existing file. Keep the prior file until
    // the replacement is visible, and roll back failed renames.
    const std::string backup = dst + ".bak";
    if (rename(dst.c_str(), backup.c_str())) return false;
    if (rename(src.c_str(), dst.c_str())) {
      rename(backup.c_str(), dst.c_str());
      return false;
    }
    unlink(backup.c_str());
    return true;
  }
};

Volume g_storage("/fs"), g_card("/sd/arclet"), g_tmp("/tmp");

void mountCard() {
#if defined(ARCLET_SD_CS)
  constexpr int pins[] = {ARCLET_SD_SCK, ARCLET_SD_MOSI, ARCLET_SD_MISO, ARCLET_SD_CS};
#elif defined(ARCLET_BOARD_BREADBOARD_MONO) && !defined(ARCLET_STUDIO_QEMU)
  constexpr int pins[] = {14, 13, 27, 26};
#elif defined(ARCLET_BOARD_H1_S3_R1) && !defined(ARCLET_STUDIO_QEMU)
  constexpr int pins[] = {39, 40, 41, 42};
#else
  constexpr int pins[] = {-1, -1, -1, -1};
#endif
  if (pins[0] < 0) return;
  spi_bus_config_t bus = {};
  bus.sclk_io_num = pins[0];
  bus.mosi_io_num = pins[1];
  bus.miso_io_num = pins[2];
  bus.quadwp_io_num = bus.quadhd_io_num = -1;
  if (spi_bus_initialize(SPI3_HOST, &bus, SPI_DMA_CH_AUTO) != ESP_OK) return;
  if (!mountSpiCard(SPI3_HOST, pins[3])) spi_bus_free(SPI3_HOST);
}

}  // namespace

bool mountSpiCard(spi_host_device_t bus, int cs) {
  sdmmc_host_t host = SDSPI_HOST_DEFAULT();
  host.slot = bus;
  sdspi_device_config_t dev = SDSPI_DEVICE_CONFIG_DEFAULT();
  dev.host_id = bus;
  dev.gpio_cs = gpio_num_t(cs);
  esp_vfs_fat_mount_config_t cfg = {};
  cfg.max_files = 4;
  sdmmc_card_t *card = nullptr;
  if (esp_vfs_fat_sdspi_mount("/sd", &host, &dev, &cfg, &card) != ESP_OK) return false;
  g_card.cardReady();
  return true;
}

namespace {
nvs_handle_t prefs() {
  static nvs_handle_t h = 0;
  static bool open = false;
  if (!open) open = nvs_open("arclet", NVS_READWRITE, &h) == ESP_OK;
  return open ? h : 0;
}
}  // namespace

Fs &fsStorage() { return g_storage; }
Fs &fsCard() { return g_card; }

Fs *tmpAcquire() {
  if (!ota::spareAcquire()) return nullptr;
  const auto *part = esp_ota_get_next_update_partition(nullptr);
  if (part && part != esp_ota_get_running_partition() && g_tmp.begin(part, true)) return &g_tmp;
  ota::spareRelease();
  return nullptr;
}
void tmpRelease() {
  g_tmp.end();
  ota::spareRelease();
}

bool fsBegin() {
  const auto *part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "fs");
  if (!g_storage.begin(part)) {
    hal::log("[fs] cannot mount unified fs; check layout and backup\n");
    return false;
  }
  mountCard();
  for (auto *fs : {&g_storage, &g_card}) {
    if (!fs->mounted()) continue;
    for (auto dir : {"/games", "/apps", "/saves", "/store"}) fs->mkdir(dir);
  }
  return true;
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
