#include "kernel/volumes.h"
#include "kernel/saves.h"
#include "kernel/settings.h"

#include <string.h>

#include "hal/hal.h"
#include "hal/storage.h"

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

hal::Sem *g_lock = nullptr;
bool g_mounted = false;
hal::Fs *g_volume = nullptr;
std::string g_id;  // empty: no game open
uint32_t g_quota = kDefaultQuota;
std::vector<Record> g_records;
bool g_dirty = false;
uint32_t g_first_dirty = 0, g_last_dirty = 0;

struct Lock {
  Lock() { hal::semTake(g_lock, hal::kForever); }
  ~Lock() { hal::semGive(g_lock); }
};

// Slot zero keeps the original directory, including pre-profile Java ME saves.
std::string path(const char *ext) { return directory() + "/" + g_id + ext; }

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
  std::vector<uint8_t> b;
  if (!g_volume->read(path(".sav").c_str(), b)) return;
  if (b.size() < 6 || memcmp(b.data(), kMagic, 4) != 0 || b[4] != kVersion) {
    hal::log("[saves] %s.sav: unknown format, ignored\n", g_id.c_str());
    return;
  }
  size_t at = 6;
  for (int i = 0; i < b[5]; i++) {
    if (at >= b.size()) break;
    const uint8_t nl = b[at++];
    if (nl == 0 || nl > kMaxName || at + nl + 2 > b.size()) break;
    Record r;
    r.name.assign(reinterpret_cast<const char *>(&b[at]), nl);
    at += nl;
    const size_t len = b[at] | (b[at + 1] << 8);
    at += 2;
    if (at + len > b.size()) break;
    r.data.assign(b.begin() + at, b.begin() + at + len);
    at += len;
    g_records.push_back(std::move(r));
  }
}

void markDirty() {
  const uint32_t now = hal::millis();
  if (!g_dirty) g_first_dirty = now;
  g_last_dirty = now;
  g_dirty = true;
}
}  // namespace

std::string directory() { return Profiles::key("/saves", settings::get().players.active); }

bool available(const char *id) {
  return volumes::target(volumes::Saves, directory() + "/" + id + ".sav").mounted();
}

bool begin() {
  if (!g_lock) g_lock = hal::mutexNew();
  hal::Fs &fs = hal::fsStorage();
  g_mounted = fs.mounted();
  if (!g_mounted) return false;
  fs.mkdir("/saves");
  hal::log("[saves] storage: %u of %u KB used\n", unsigned(fs.usedBytes() / 1024), unsigned(fs.totalBytes() / 1024));
  return true;
}

void open(const char *game_id, uint32_t quota) {
  Lock l;
  g_id = game_id;
  g_quota = quota;
  g_dirty = false;
  if (g_mounted) {
    g_volume = &volumes::target(volumes::Saves, path(".sav"));
    g_volume->mkdir(directory().c_str());
    load();
  } else g_records.clear();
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
  std::string dst, id;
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
    dst = path(".sav");
    id = g_id;
  }
  const uint32_t t0 = hal::millis();
  auto &flash = hal::fsStorage();
  const auto tag = dst + ".sd";
  const bool tagged = g_volume != &hal::fsCard() || flash.exists(tag.c_str()) || flash.writeAtomic(tag.c_str(), "1", 1);
  const bool ok = tagged && g_volume->writeAtomic(dst.c_str(), blob.data(), blob.size());
  hal::log("[saves] %s.sav: %u B written in %u ms%s\n", id.c_str(), unsigned(blob.size()),
           unsigned(hal::millis() - t0), ok ? "" : " -- FAILED");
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
    const uint32_t now = hal::millis();
    due = g_dirty && (now - g_last_dirty >= kQuietMs || now - g_first_dirty >= kMaxDelayMs);
  }
  if (due) flush();
}

void list() {
  for (bool card : {false, true})
    for (auto &e : volumes::disk(card).list(directory().c_str()))
      hal::log("[saves] %s %s  %u B\n", card ? "SD" : "Flash", e.name.c_str(), unsigned(e.size));
}

void eraseAll() {
  for (bool card : {false, true}) {
    auto &fs = volumes::disk(card);
    for (int i = 0; i < Profiles::limit; ++i) {
      const auto dir = Profiles::key("/saves", i);
      for (const auto &entry : fs.list(dir.c_str())) {
        const auto pos = entry.name.rfind(".sav");
        if (pos == std::string::npos) continue;
        const auto suffix = entry.name.substr(pos);
        if (suffix == ".sav" || suffix == ".sav.sd" || suffix == ".sav.tmp" || suffix == ".sav.bak")
          fs.remove((dir + "/" + entry.name).c_str());
      }
    }
  }
}

bool eraseGame(const char *game_id) {
  const std::string p = directory() + "/" + game_id + ".sav";
  auto &fs = volumes::target(volumes::Saves, p);
  return !fs.exists(p.c_str()) || volumes::remove(&fs == &hal::fsCard(), p);
}

bool migrateGame(const std::string &old_id, const std::string &new_id) {
  const std::string from = directory() + "/" + old_id + ".sav";
  const std::string to = directory() + "/" + new_id + ".sav";
  auto &fs = volumes::target(volumes::Saves, from);
  if (volumes::target(volumes::Saves, to).exists(to.c_str()) || !fs.exists(from.c_str())) return true;
  if (!fs.renameFile(from.c_str(), to.c_str())) return false;
  if (&fs == &hal::fsCard()) hal::fsStorage().renameFile((from + ".sd").c_str(), (to + ".sd").c_str());
  return true;
}

uint32_t bytesFor(const char *game_id) {
  const std::string name = std::string(game_id) + ".sav";
  for (bool card : {false, true})
    for (auto &e : volumes::disk(card).list(directory().c_str()))
      if (e.name == name) return e.size;
  return 0;
}

}  // namespace arclet::saves
