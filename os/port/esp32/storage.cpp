// The permanent Flash and optional FAT card use the same VFS operations.
#include <esp_vfs_fat.h>
#include <esp_ota_ops.h>
#include <driver/sdspi_host.h>
#include <diskio_impl.h>
#include <diskio_sdmmc.h>
#include <sdmmc_cmd.h>
#include "hal/ota.h"
#include <dirent.h>
#include <esp_littlefs.h>
#include <nvs.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <string>

#include "hal/hal.h"
#include "hal/storage.h"
#include "port/esp32/sd_card.h"

#if defined(ARCLET_STUDIO_QEMU) && (defined(ARCLET_BOARD_KODECK_V05) || defined(ARCLET_STUDIO_S3))
#include <driver/sdmmc_host.h>
#include "port/esp32/studio_peripherals.h"
#endif

namespace arclet::hal {

namespace {
esp_err_t checkBlank(const esp_partition_t *part, bool &blank) {
#if defined(ARCLET_STUDIO_QEMU) && defined(CONFIG_IDF_TARGET_ESP32S3)
  // On a fresh virtual flash, the SPI read loop can exceed Studio's boot timeout.
  const void *mapped = nullptr;
  esp_partition_mmap_handle_t handle;
  if (esp_partition_mmap(part, 0, part->size, ESP_PARTITION_MMAP_DATA, &mapped, &handle) == ESP_OK) {
    const auto *bytes = static_cast<const uint8_t *>(mapped);
    blank = std::all_of(bytes, bytes + part->size, [](uint8_t v) { return v == 0xff; });
    esp_partition_munmap(handle);
    return ESP_OK;
  }
#endif
  uint8_t bytes[256];
  blank = true;
  for (size_t i = 0; blank && i < part->size; i += sizeof bytes) {
    const auto error = esp_partition_read(part, i, bytes, sizeof bytes);
    if (error != ESP_OK) return error;
    blank = std::all_of(std::begin(bytes), std::end(bytes), [](uint8_t v) { return v == 0xff; });
  }
  return ESP_OK;
}

// True when no block looks like a littlefs superblock ("littlefs" 8 bytes in). All blocks:
// an older split layout or a damaged volume may keep one away from the start.
bool withoutLittlefs(const esp_partition_t *part) {
  constexpr size_t kBlock = 4096;
  char magic[8];
  for (size_t at = 0; at + kBlock <= part->size; at += kBlock)
    if (esp_partition_read(part, at + 8, magic, sizeof magic) != ESP_OK || !memcmp(magic, "littlefs", sizeof magic))
      return false;
  return true;
}

class Volume : public Fs {
 public:
  explicit Volume(const char *base) : base_(base) {}
  bool begin(const esp_partition_t *part, bool scratch = false) {
    if (!part) return false;
    esp_vfs_littlefs_conf_t c = {};
    c.base_path = base_;
    c.partition = part;
    // Never auto-format an old split layout or a damaged user volume.
    bool format = scratch;
    if (!scratch && checkBlank(part, format) != ESP_OK) return false;
    c.format_if_mount_failed = format;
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
    for (auto dir : {"/games", "/apps", "/store", "/saves", "/saves2", "/saves3", "/saves4"}) {
      for (const auto &e : list(dir)) {
        auto pos = e.name.rfind(".bak");
        if (pos == std::string::npos || pos < 5 || pos + 4 != e.name.size()) continue;
        auto ext = e.name.substr(pos - 4, 4);
        if (ext != ".sav" && ext != ".arc" && ext != ".j2p" && ext != ".ico") continue;
        auto path = std::string(dir) + "/" + e.name.substr(0, pos);
        auto backup = path + ".bak";
        if (exists(path.c_str())) remove(backup.c_str());
        else renameFile(backup.c_str(), path.c_str());
      }
    }
  }
  void cardOffline() { mounted_ = false; }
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
sdmmc_card_t g_sd;
BYTE g_drive;
char g_fatDrive[] = "0:";
FATFS *g_fat = nullptr;
CardState g_cardState = CardState::Unavailable;

void mountFat() {
  const auto result = f_mount(g_fat, g_fatDrive, 1);
  g_cardState = CardState::Unavailable;
  if (result == FR_NO_FILESYSTEM) {
    g_cardState = CardState::NeedsFormat;
    hal::log("[sd] no supported FAT filesystem\n");
  } else if (result == FR_OK) {
    g_cardState = CardState::Mounted;
    g_card.cardReady();
    for (auto dir : {"/games", "/apps", "/saves", "/store"}) g_card.mkdir(dir);
  } else {
    hal::log("[sd] FAT mount failed (%d)\n", int(result));
  }
}

bool registerCard(const sdmmc_host_t &host) {
  if (ff_diskio_get_drive(&g_drive) != ESP_OK || sdmmc_card_init(&host, &g_sd) != ESP_OK)
    return false;
  g_fatDrive[0] = '0' + g_drive;
  const esp_vfs_fat_conf_t config = {"/sd", g_fatDrive, 4};
  if (esp_vfs_fat_register(&config, &g_fat) != ESP_OK) {
    sdmmc_card_deinit(&g_sd);
    return false;
  }
  ff_diskio_register_sdmmc(g_drive, &g_sd);
  mountFat();
  return true;
}

void mountCard() {
#if defined(ARCLET_STUDIO_QEMU) && (defined(ARCLET_BOARD_KODECK_V05) || defined(ARCLET_STUDIO_S3))
  const uint32_t config = studio::peripheralConfig();
  if (!(config & studio::kCard)) return;
  sdmmc_host_t host = SDMMC_HOST_DEFAULT();
  host.slot = SDMMC_HOST_SLOT_0;
  sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
  slot.width = 1;
  if (sdmmc_host_init() != ESP_OK) return;
  if (sdmmc_host_init_slot(host.slot, &slot) != ESP_OK || !registerCard(host))
    sdmmc_host_deinit();
#else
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
  if (!attachSpiCard(SPI3_HOST, pins[3])) spi_bus_free(SPI3_HOST);
#endif
}

}  // namespace

bool attachSpiCard(spi_host_device_t bus, int cs) {
  sdmmc_host_t host = SDSPI_HOST_DEFAULT();
  sdspi_device_config_t dev = SDSPI_DEVICE_CONFIG_DEFAULT();
  dev.host_id = bus;
  dev.gpio_cs = gpio_num_t(cs);
  if (sdspi_host_init() != ESP_OK || sdspi_host_init_device(&dev, &host.slot) != ESP_OK)
    return false;
  if (registerCard(host)) return true;
  sdspi_host_remove_device(host.slot);
  return false;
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
CardState cardState() { return g_cardState; }

bool formatCard() {
  if (g_cardState == CardState::Unavailable || sdmmc_get_status(&g_sd) != ESP_OK)
    return false;
  constexpr size_t workSize = 4096;
  void *work = ff_memalloc(workSize);
  if (!work) return false;

  g_card.cardOffline();
  f_mount(nullptr, g_fatDrive, 0);
  const LBA_t partitions[] = {100, 0, 0, 0};
  const MKFS_PARM options = {FM_ANY, 2, 0, 0, 0};
  auto result = f_fdisk(g_drive, partitions, work);
  if (result == FR_OK) result = f_mkfs(g_fatDrive, &options, work, workSize);
  ff_memfree(work);
  hal::log("[sd] format result: %d\n", int(result));
  mountFat();
  return result == FR_OK && g_card.mounted();
}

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

namespace {
bool g_foreign = false;
const esp_partition_t *storagePartition() {
  return esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "fs");
}
void makeFolders() {
  for (auto dir : {"/games", "/apps", "/saves", "/store"}) g_storage.mkdir(dir);
}
}  // namespace

bool fsBegin() {
  const auto *part = storagePartition();
  if (!g_storage.begin(part)) {
    g_foreign = part && withoutLittlefs(part);
    hal::log("[fs] cannot mount unified fs; %s\n",
             g_foreign ? "it holds another firmware's data" : "check layout and backup");
    return false;
  }
  mountCard();
  makeFolders();
  return true;
}

bool storageForeign() { return g_foreign; }

bool formatStorage() {
  if (!g_foreign || g_storage.mounted()) return false;
  const bool ok = g_storage.begin(storagePartition(), true);
  hal::log("[fs] format internal storage: %s\n", ok ? "ok" : "failed");
  if (!ok) return false;
  g_foreign = false;
  makeFolders();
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
bool setStrConfirmed(const char *key, const char *v) {
  const auto h=prefs();
  return h && nvs_set_str(h,key,v)==ESP_OK && nvs_commit(h)==ESP_OK && getStr(key,"") == v;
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
