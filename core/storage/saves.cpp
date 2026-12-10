#include "storage/saves.h"

#include <Arduino.h>
#include <LittleFS.h>
#include <freertos/semphr.h>

#include <string>
#include <vector>

namespace arclet::saves {

namespace {
// File format: "ARCS", u8 version, u8 count, then per record:
// u8 name_len, name bytes, u16 data_len (little endian), data bytes.
constexpr uint8_t kMagic[4] = {'A', 'R', 'C', 'S'};
constexpr uint8_t kVersion = 1;
constexpr size_t kMaxName = 32;
constexpr uint32_t kQuietMs = 1000;   // flush after this long without writes...
constexpr uint32_t kMaxDelayMs = 5000;  // ...but no later than this after the first one

struct Record {
  std::string name;
  std::vector<uint8_t> data;
};

SemaphoreHandle_t g_lock = nullptr;
bool g_mounted = false;
std::string g_id;  // empty: no game open
uint32_t g_quota = kDefaultQuota;
std::vector<Record> g_records;
bool g_dirty = false;
uint32_t g_first_dirty = 0, g_last_dirty = 0;

struct Lock {
  Lock() { xSemaphoreTake(g_lock, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(g_lock); }
};

std::string path(const char *ext) { return "/saves/" + g_id + ext; }

Record *find(const char *name) {
  for (auto &r : g_records)
    if (r.name == name) return &r;
  return nullptr;
}

uint32_t used() {
  uint32_t n = 0;
  for (auto &r : g_records) n += r.data.size();
  return n;
}

bool validName(const char *name) {
  const size_t n = strnlen(name, kMaxName + 1);
  return n > 0 && n <= kMaxName;
}

void load() {
  g_records.clear();
  File f = LittleFS.open(path(".sav").c_str(), "r");
  if (!f) return;
  uint8_t head[6];
  if (f.read(head, 6) != 6 || memcmp(head, kMagic, 4) != 0 || head[4] != kVersion) {
    Serial.printf("[saves] %s.sav: unknown format, ignored\n", g_id.c_str());
    return;
  }
  for (int i = 0; i < head[5]; i++) {
    Record r;
    uint8_t nl;
    uint8_t len[2];
    if (f.read(&nl, 1) != 1 || nl == 0 || nl > kMaxName) break;
    r.name.resize(nl);
    if (f.read(reinterpret_cast<uint8_t *>(&r.name[0]), nl) != nl || f.read(len, 2) != 2) break;
    r.data.resize(len[0] | (len[1] << 8));
    if (f.read(r.data.data(), r.data.size()) != r.data.size()) break;
    g_records.push_back(std::move(r));
  }
}

void markDirty() {
  const uint32_t now = millis();
  if (!g_dirty) g_first_dirty = now;
  g_last_dirty = now;
  g_dirty = true;
}
}  // namespace

bool begin() {
  if (!g_lock) g_lock = xSemaphoreCreateMutex();
  // formatOnFail: a new board (or a broken partition) gets an empty file system.
  g_mounted = LittleFS.begin(true, "/fs", 4, "storage");
  if (!g_mounted) {
    Serial.println("[saves] storage partition not mounted, saves are off");
    return false;
  }
  LittleFS.mkdir("/saves");
  Serial.printf("[saves] storage: %u of %u KB used\n", unsigned(LittleFS.usedBytes() / 1024),
                unsigned(LittleFS.totalBytes() / 1024));
  return true;
}

void open(const char *game_id, uint32_t quota) {
  Lock l;
  g_id = game_id;
  g_quota = quota;
  g_dirty = false;
  if (g_mounted) load();
  else g_records.clear();
}

void close() {
  flush();
  Lock l;
  g_id.clear();
  g_records.clear();
  g_records.shrink_to_fit();
}

int32_t get(const char *name, void *buf, uint32_t size) {
  if (!validName(name)) return kErrBadName;
  Lock l;
  if (g_id.empty()) return kErrNoGame;
  const Record *r = find(name);
  if (!r) return 0;
  const uint32_t n = r->data.size() < size ? r->data.size() : size;
  memcpy(buf, r->data.data(), n);
  return n;
}

int32_t set(const char *name, const void *buf, uint32_t size) {
  if (!validName(name)) return kErrBadName;
  Lock l;
  if (g_id.empty()) return kErrNoGame;
  Record *r = find(name);
  const uint32_t old = r ? r->data.size() : 0;
  if (used() - old + size > g_quota) return kErrQuota;
  if (r && r->data.size() == size && memcmp(r->data.data(), buf, size) == 0) return size;  // no change
  if (!r) {
    g_records.push_back({name, {}});
    r = &g_records.back();
  }
  r->data.assign(static_cast<const uint8_t *>(buf), static_cast<const uint8_t *>(buf) + size);
  markDirty();
  return size;
}

int32_t erase(const char *name) {
  if (!validName(name)) return kErrBadName;
  Lock l;
  if (g_id.empty()) return kErrNoGame;
  for (size_t i = 0; i < g_records.size(); i++) {
    if (g_records[i].name == name) {
      g_records.erase(g_records.begin() + i);
      markDirty();
      return 1;
    }
  }
  return 0;
}

bool flush() {
  // Snapshot under the lock; the slow flash write happens without it.
  std::vector<uint8_t> blob;
  std::string tmp, dst, id;
  {
    Lock l;
    if (!g_dirty || g_id.empty() || !g_mounted) return true;
    blob.insert(blob.end(), kMagic, kMagic + 4);
    blob.push_back(kVersion);
    blob.push_back(uint8_t(g_records.size()));
    for (auto &r : g_records) {
      blob.push_back(uint8_t(r.name.size()));
      blob.insert(blob.end(), r.name.begin(), r.name.end());
      blob.push_back(uint8_t(r.data.size()));
      blob.push_back(uint8_t(r.data.size() >> 8));
      blob.insert(blob.end(), r.data.begin(), r.data.end());
    }
    g_dirty = false;
    tmp = path(".tmp");
    dst = path(".sav");
    id = g_id;
  }
  const int64_t t0 = esp_timer_get_time();
  File f = LittleFS.open(tmp.c_str(), "w");
  bool ok = f && f.write(blob.data(), blob.size()) == blob.size();
  if (f) f.close();
  // littlefs rename replaces the old file atomically: power loss leaves old or new.
  ok = ok && LittleFS.rename(tmp.c_str(), dst.c_str());
  Serial.printf("[saves] %s.sav: %u B written in %u ms%s\n", id.c_str(), unsigned(blob.size()),
                unsigned((esp_timer_get_time() - t0) / 1000), ok ? "" : " -- FAILED");
  if (!ok) {
    Lock l;
    if (g_id == id) markDirty();  // try again on the next poll
  }
  return ok;
}

void poll() {
  bool due;
  {
    Lock l;
    const uint32_t now = millis();
    due = g_dirty && (now - g_last_dirty >= kQuietMs || now - g_first_dirty >= kMaxDelayMs);
  }
  if (due) flush();
}

void list() {
  if (!g_mounted) return;
  File dir = LittleFS.open("/saves");
  Serial.printf("[saves] storage: %u of %u KB used\n", unsigned(LittleFS.usedBytes() / 1024),
                unsigned(LittleFS.totalBytes() / 1024));
  for (File f = dir.openNextFile(); f; f = dir.openNextFile())
    Serial.printf("[saves]   %s  %u B\n", f.name(), unsigned(f.size()));
}

}  // namespace arclet::saves
