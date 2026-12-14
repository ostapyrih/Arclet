#include "kernel/volumes.h"
#include "kernel/saves.h"
#include "kernel/settings.h"

#include <string.h>
#include <algorithm>
#include <cerrno>
#include <climits>
#include <memory>

#include "hal/hal.h"
#include "hal/storage.h"

#include <string>
#include <vector>

namespace arclet::saves {

namespace {
// ARCS: magic, version, count, then name length (u8), name, length, data.
// Version 1 has a u8 count and u16 lengths.
// Version 2 uses u32 counts and lengths. All integers are little-endian.
constexpr uint32_t kQuietMs = 1000;   // flush after this long without writes...
constexpr uint32_t kMaxDelayMs = 5000;  // ...but no later than this after the first one

struct Record {
  std::string name;
  std::vector<uint8_t> data;
};

hal::Sem *g_lock = nullptr;
bool g_mounted = false;
bool g_transient = false;
hal::Fs *g_volume = nullptr;
std::string g_id;  // empty: no game open
std::string g_path, g_stage;
uint32_t g_quota = kDefaultQuota;
std::vector<Record> g_records;  // only pending legacy writes, never a whole archive
FILE *g_writer = nullptr;
uint32_t g_remaining = 0;
bool g_dirty = false;
uint32_t g_first_dirty = 0, g_last_dirty = 0;

struct Lock {
  Lock() { hal::semTake(g_lock, hal::kForever); }
  ~Lock() { hal::semGive(g_lock); }
};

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
  return name && *name && strnlen(name, ARC_SAVE_NAME_MAX + 1) <= ARC_SAVE_NAME_MAX;
}

using File = std::unique_ptr<FILE, decltype(&fclose)>;

bool getNumber(FILE *f, unsigned bytes, uint32_t &value) {
  uint8_t b[4];
  if (fread(b, 1, bytes, f) != bytes) return false;
  value = 0;
  for (unsigned i = 0; i < bytes; ++i) value |= uint32_t(b[i]) << (8 * i);
  return true;
}

bool putNumber(FILE *f, unsigned bytes, uint32_t value) {
  uint8_t b[4];
  for (unsigned i = 0; i < bytes; ++i) b[i] = uint8_t(value >> (8 * i));
  return fwrite(b, 1, bytes, f) == bytes;
}

struct Archive {
  File file{nullptr, fclose};
  long end = 0;
  unsigned lengthBytes = 2;
  uint32_t left = 0;

  bool open() {
    if (!g_volume || !g_volume->mounted()) return false;
    errno = 0;
    file.reset(g_volume->openRead(g_path.c_str()));
    if (!file) return errno == ENOENT;
    auto *f = file.get();
    if (fseek(f, 0, SEEK_END) || (end = ftell(f)) < 6 || fseek(f, 0, SEEK_SET)) return false;
    char header[5];
    if (fread(header, 1, sizeof header, f) != sizeof header || memcmp(header, "ARCS", 4)) return false;
    if (header[4] == 2) lengthBytes = 4;
    else if (header[4] != 1) return false;
    return getNumber(f, lengthBytes == 2 ? 1 : 4, left);
  }

  // 1: record positioned at its payload, 0: end, -1: invalid/incomplete file.
  int next(ArcSaveEntry &entry) {
    auto *f = file.get();
    if (!left) return !f || ftell(f) == end ? 0 : -1;
    --left;
    const int n = fgetc(f);
    if (n <= 0 || n > ARC_SAVE_NAME_MAX || fread(entry.name, 1, n, f) != size_t(n) ||
        memchr(entry.name, 0, n) || !getNumber(f, lengthBytes, entry.size)) return -1;
    entry.name[n] = 0;
    const long pos = ftell(f);
    return pos >= 0 && pos <= end && entry.size <= uint64_t(end - pos) ? 1 : -1;
  }

  bool skip(uint32_t size) { return fseek(file.get(), long(size), SEEK_CUR) == 0; }
};

void markDirty() {
  const uint32_t now = hal::millis();
  if (!g_dirty) g_first_dirty = now;
  g_last_dirty = now;
  g_dirty = true;
}

int32_t lookup(const char *name, uint32_t offset, void *buf, uint32_t size) {
  Archive archive;
  if (!archive.open()) return ARC_SAVE_EIO;
  ArcSaveEntry entry{};
  for (int result; (result = archive.next(entry)) != 0;) {
    if (result < 0) return ARC_SAVE_EIO;
    if (!strcmp(entry.name, name)) {
      if (offset >= entry.size || !size) return 0;
      const uint32_t n = std::min(size, entry.size - offset);
      return archive.skip(offset) && fread(buf, 1, n, archive.file.get()) == n ? int32_t(n) : ARC_SAVE_EIO;
    }
    if (!archive.skip(entry.size)) return ARC_SAVE_EIO;
  }
  return ARC_SAVE_ENOTFOUND;
}

bool unchanged(const char *name, const void *buf, uint32_t size) {
  Archive archive;
  if (!archive.open()) return false;
  ArcSaveEntry entry{};
  for (int result; (result = archive.next(entry)) > 0;) {
    if (!strcmp(entry.name, name)) {
      if (entry.size != size) return false;
      uint8_t chunk[hal::kFileStreamChunk];
      const auto *expected = static_cast<const uint8_t *>(buf);
      while (size) {
        const auto n = std::min<uint32_t>(size, sizeof chunk);
        if (fread(chunk, 1, n, archive.file.get()) != n || memcmp(chunk, expected, n)) return false;
        size -= n;
        expected += n;
      }
      return true;
    }
    if (!archive.skip(entry.size)) return false;
  }
  return false;
}

bool putEntry(FILE *f, unsigned width, const char *name, uint32_t size) {
  const auto n = strlen(name);
  return putNumber(f, 1, n) && fwrite(name, 1, n, f) == n && putNumber(f, width, size);
}

bool copyPayload(FILE *from, FILE *to, uint32_t size) {
  uint8_t buf[hal::kFileStreamChunk];
  while (size) {
    const auto n = std::min<uint32_t>(size, sizeof buf);
    if (fread(buf, 1, n, from) != n || fwrite(buf, 1, n, to) != n) return false;
    size -= n;
  }
  return true;
}

bool publish() {
  auto &flash = hal::fsStorage();
  const auto tag = g_path + ".sd";
  if (g_volume == &hal::fsCard() && !flash.exists(tag.c_str()) && !flash.writeAtomic(tag.c_str(), "1", 1))
    return false;
  return g_volume->renameFile(g_stage.c_str(), g_path.c_str());
}

// Make a new archive, excluding replaced/deleted records. It contains the
// unchanged records plus pending legacy writes or the new stream's header.
// Returns 0 for a deletion of a missing entry (no stage), 1 for a ready stage.
int32_t rebuild(const char *name, bool deleting, uint32_t size, FILE *&stage) {
  auto replaced = [&](const char *key) { return name ? !strcmp(name, key) : find(key) != nullptr; };
  uint64_t count = 0, payload = 0, names = 0;
  auto add = [&](size_t len, uint32_t bytes) { ++count; names += 1 + len; payload += bytes; };
  if (!name) {
    for (const auto &r : g_records) add(r.name.size(), r.data.size());
  } else if (!deleting) {
    add(strlen(name), size);
  }
  bool removed = false;
  {
    Archive archive;
    if (!archive.open()) return ARC_SAVE_EIO;
    ArcSaveEntry entry{};
    for (int result; (result = archive.next(entry)) != 0;) {
      if (result < 0) return ARC_SAVE_EIO;
      if (replaced(entry.name)) removed = true;
      else add(strlen(entry.name), entry.size);
      if (!archive.skip(entry.size)) return ARC_SAVE_EIO;
    }
  }
  if (deleting && !removed) return 0;
  constexpr unsigned width = 4;
  if (payload + names + width * count + 9 > LONG_MAX) return ARC_SAVE_EIO;
  File out(g_volume->openStage(g_stage.c_str()), fclose);
  if (!out) return ARC_SAVE_EIO;
  auto *f = out.get();
  if (fwrite("ARCS", 1, 4, f) != 4 || fputc(2, f) == EOF ||
      !putNumber(f, width, uint32_t(count))) return ARC_SAVE_EIO;
  Archive archive;
  if (!archive.open()) return ARC_SAVE_EIO;
  ArcSaveEntry entry{};
  for (int result; (result = archive.next(entry)) != 0;) {
    if (result < 0) return ARC_SAVE_EIO;
    if (replaced(entry.name)) {
      if (!archive.skip(entry.size)) return ARC_SAVE_EIO;
    } else if (!putEntry(f, width, entry.name, entry.size) || !copyPayload(archive.file.get(), f, entry.size)) {
      return ARC_SAVE_EIO;
    }
  }
  if (!name) {
    for (const auto &r : g_records)
      if (!putEntry(f, width, r.name.c_str(), r.data.size()) ||
          fwrite(r.data.data(), 1, r.data.size(), f) != r.data.size()) return ARC_SAVE_EIO;
  } else if (!deleting && !putEntry(f, width, name, size)) {
    return ARC_SAVE_EIO;
  }
  stage = out.release();
  return 1;
}

bool flushLocked() {
  if (g_transient || !g_dirty || g_id.empty()) return true;
  if (g_writer) return false;
  FILE *stage = nullptr;
  const bool ok = rebuild(nullptr, false, 0, stage) > 0 && fclose(stage) == 0 && publish();
  if (ok) {
    g_dirty = false;
    g_records.clear();
  } else if (g_volume) {
    g_volume->remove(g_stage.c_str());
  }
  return ok;
}

int32_t namedStatus() {
  if (g_id.empty()) return ARC_SAVE_ENOGAME;
  return g_volume && g_volume->mounted() ? 0 : ARC_SAVE_EIO;
}

int32_t finishLocked(bool commit) {
  if (!g_writer) return commit ? ARC_SAVE_EINVAL : 0;
  const bool closed = fclose(g_writer) == 0;
  g_writer = nullptr;
  if (commit && !g_remaining && closed && publish()) return 0;
  g_volume->remove(g_stage.c_str());
  if (!commit) return 0;
  return g_remaining ? ARC_SAVE_EINVAL : ARC_SAVE_EIO;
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

void open(const char *game_id, uint32_t quota, bool transient) {
  Lock l;
  g_id = game_id;
  g_transient = transient;
  g_quota = quota;
  g_dirty = false;
  g_volume = nullptr;
  g_records.clear();
  if (!g_transient) {
    g_path = directory() + "/" + game_id + ".sav";
    g_stage = g_path + ".tmp";
    g_volume = &volumes::target(volumes::Saves, g_path);
    g_volume->mkdir(directory().c_str());
    if (g_volume->exists(g_stage.c_str())) g_volume->remove(g_stage.c_str());
  }
}

void close() {
  Lock l;
  finishLocked(false);
  if (!flushLocked()) hal::log("[saves] %s.sav: write failed\n", g_id.c_str());
  g_id.clear();
  g_volume = nullptr;
  g_records.clear();
  g_records.shrink_to_fit();
}

int32_t get(const char *name, void *buf, uint32_t size) {
  if (!validName(name)) return kErrBadName;
  if (!buf && size) return ARC_SAVE_EINVAL;
  Lock l;
  if (g_id.empty()) return kErrNoGame;
  const Record *r = find(name);
  if (!r) {
    if (g_transient) return 0;
    const int32_t bytes = lookup(name, 0, buf, std::min<uint32_t>(size, INT32_MAX));
    return bytes == ARC_SAVE_ENOTFOUND ? 0 : bytes;
  }
  const auto n = std::min<size_t>(r->data.size(), size);
  if (n) memcpy(buf, r->data.data(), n);
  return n;
}

int32_t set(const char *name, const void *buf, uint32_t size) {
  if (!validName(name)) return kErrBadName;
  if (!buf && size) return ARC_SAVE_EINVAL;
  Lock l;
  if (g_id.empty()) return kErrNoGame;
  if (g_writer) return ARC_SAVE_EBUSY;
  if (size > g_quota) return kErrQuota;
  Record *r = find(name);
  if (!r && !g_transient && unchanged(name, buf, size)) return size;
  const uint32_t old = r ? r->data.size() : 0;
  if (size > g_quota - (used() - old) || (!r && g_records.size() >= UINT8_MAX)) {
    if (g_transient) return kErrQuota;
    if (!flushLocked()) return ARC_SAVE_EIO;
    r = nullptr;
  }
  if (r && r->data.size() == size && (!size || memcmp(r->data.data(), buf, size) == 0)) return size;
  if (!r) {
    g_records.push_back({name, {}});
    r = &g_records.back();
  }
  r->data.resize(size);
  if (size) memcpy(r->data.data(), buf, size);
  markDirty();
  return size;
}

int32_t erase(const char *name) {
  if (!validName(name)) return kErrBadName;
  if (!g_transient) return deleteNamed(name);
  Lock l;
  if (g_id.empty()) return kErrNoGame;
  for (size_t i = 0; i < g_records.size(); i++) {
    if (g_records[i].name == name) {
      g_records.erase(g_records.begin() + i);
      return 1;
    }
  }
  return 0;
}

bool flush() {
  Lock l;
  return flushLocked();
}

void poll() {
  Lock l;
  const uint32_t now = hal::millis();
  if (g_dirty && !g_transient && (now - g_last_dirty >= kQuietMs || now - g_first_dirty >= kMaxDelayMs) &&
      !flushLocked()) g_first_dirty = g_last_dirty = now;
}

int32_t readNamed(const char *name, uint32_t offset, void *buf, uint32_t size) {
  if (!validName(name)) return ARC_SAVE_EBADNAME;
  if ((!buf && size) || size > INT32_MAX) return ARC_SAVE_EINVAL;
  Lock l;
  const auto status = namedStatus();
  if (status < 0) return status;
  if (const auto *record = find(name)) {
    const auto n = offset < record->data.size() ? std::min<size_t>(size, record->data.size() - offset) : 0;
    if (n) memcpy(buf, record->data.data() + offset, n);
    return n;
  }
  return lookup(name, offset, buf, size);
}

int32_t listNamed(uint32_t index, ArcSaveEntry *entry) {
  if (!entry) return ARC_SAVE_EINVAL;
  Lock l;
  const auto status = namedStatus();
  if (status < 0) return status;
  if (!flushLocked()) return ARC_SAVE_EIO;
  Archive archive;
  if (!archive.open()) return ARC_SAVE_EIO;
  for (;;) {
    const auto result = archive.next(*entry);
    if (result <= 0) return result < 0 ? ARC_SAVE_EIO : 0;
    if (index-- == 0) return 1;
    if (!archive.skip(entry->size)) return ARC_SAVE_EIO;
  }
}

int32_t deleteNamed(const char *name) {
  if (!validName(name)) return ARC_SAVE_EBADNAME;
  Lock l;
  const auto status = namedStatus();
  if (status < 0) return status;
  if (g_writer) return ARC_SAVE_EBUSY;
  if (!flushLocked()) return ARC_SAVE_EIO;
  FILE *stage = nullptr;
  const auto result = rebuild(name, true, 0, stage);
  if (!result) return 0;
  if (result > 0 && fclose(stage) == 0 && publish()) return 1;
  g_volume->remove(g_stage.c_str());
  return ARC_SAVE_EIO;
}

int32_t beginNamed(const char *name, uint32_t size) {
  if (!validName(name)) return ARC_SAVE_EBADNAME;
  Lock l;
  const auto status = namedStatus();
  if (status < 0) return status;
  if (g_writer) return ARC_SAVE_EBUSY;
  if (!flushLocked()) return ARC_SAVE_EIO;
  if (rebuild(name, false, size, g_writer) < 0) {
    g_volume->remove(g_stage.c_str());
    return ARC_SAVE_EIO;
  }
  g_remaining = size;
  return 0;
}

int32_t appendNamed(const void *buf, uint32_t size) {
  Lock l;
  if (!g_writer) return ARC_SAVE_EINVAL;
  if ((!buf && size) || size > INT32_MAX || size > g_remaining) {
    finishLocked(false);
    return ARC_SAVE_EINVAL;
  }
  if (size && fwrite(buf, 1, size, g_writer) != size) {
    finishLocked(false);
    return ARC_SAVE_EIO;
  }
  g_remaining -= size;
  return size;
}

int32_t finishNamed(int commit) {
  Lock l;
  return finishLocked(commit != 0);
}

void list() {
  for (bool card : {false, true})
    for (auto &e : volumes::disk(card).list(directory().c_str()))
      hal::log("[saves] %s %s  %u B\n", card ? "SD" : "Flash", e.name.c_str(), unsigned(e.size));
}

// Achievement files are private OS data. Games cannot modify them with kv_set.
namespace {
struct AwardFile {
  uint32_t goal, progress;
  char game[33], code[25], title[49];
  uint8_t dirty;
};

std::string awardPath(const Achievement &a) {
  return directory() + "/" + a.game + "." + a.code + ".ach";
}

bool readAward(const std::string &file, Achievement &a) {
  std::vector<uint8_t> data;
  AwardFile f;
  if (!hal::fsStorage().read(file.c_str(), data) || data.size() != sizeof f) return false;
  memcpy(&f, data.data(), sizeof f);
  if (f.game[32] || f.code[24] || f.title[48]) return false;
  a = {f.game, f.code, f.title, f.goal, f.progress, bool(f.dirty)};
  return a.valid() && awardPath(a) == file;
}

bool storeAward(const Achievement &a) {
  AwardFile f{};
  f.goal = a.goal;
  f.progress = a.progress;
  f.dirty = a.dirty;
  strcpy(f.game, a.game.c_str());
  strcpy(f.code, a.code.c_str());
  strcpy(f.title, a.title.c_str());
  auto &fs = hal::fsStorage();
  fs.mkdir(directory().c_str());
  return fs.writeAtomic(awardPath(a).c_str(), &f, sizeof f);
}
}

int32_t achievement(const char *code, const char *title, uint32_t goal, uint32_t progress) {
  Lock l;
  Achievement a{g_id, code ? code : "", title ? title : "", goal, progress, true}, old;
  if (g_transient || !g_mounted || !a.valid()) return -1;
  if (readAward(awardPath(a), old)) {
    if (old.goal != goal) return -1;
    if (old.progress >= progress) return 0;
  }
  if (!storeAward(a)) return -1;
  return progress == goal ? 1 : 0;
}

std::vector<Achievement> awards(bool pending) {
  std::vector<Achievement> rows;
  for (const auto &e : hal::fsStorage().list(directory().c_str())) {
    Achievement a;
    if (e.name.size() < 5 || e.name.substr(e.name.size()-4) != ".ach" ||
        !readAward(directory() + "/" + e.name, a) || (pending && !a.dirty)) continue;
    rows.push_back(a);
    if (pending) break;
  }
  return rows;
}

bool acknowledge(const Achievement &sent, Achievement incoming) {
  Achievement local;
  if (sent.valid() && readAward(awardPath(sent), local) && local.progress == sent.progress && local.dirty) {
    local.dirty = false;
    if (!storeAward(local)) return false;
  }
  if (!incoming.valid()) return false;
  if (readAward(awardPath(incoming), local) && local.progress >= incoming.progress) return true;
  return storeAward(incoming);
}

bool canEraseProfile() {
  if (!hal::fsStorage().mounted()) return false;
  for (const auto &e : hal::fsStorage().list(directory().c_str())) {
    if (e.name.size() < 7 || e.name.substr(e.name.size()-7) != ".sav.sd") continue;
    const auto path = directory() + "/" + e.name.substr(0, e.name.size()-3);
    if (!hal::fsCard().mounted() || !hal::fsCard().exists(path.c_str())) return false;
  }
  return true;
}

namespace {
bool eraseFiles(hal::Fs &fs, const std::string &dir) {
  if (!fs.mounted()) return true;
  for (const auto &entry : fs.list(dir.c_str())) {
    if (entry.name.size()>=10 && (entry.name.rfind(".sav.cloud")==entry.name.size()-10 ||
        (entry.name.size()>=14 && entry.name.rfind(".sav.cloud.tmp")==entry.name.size()-14))) {
      if (!fs.remove((dir+"/"+entry.name).c_str())) return false;
      continue;
    }
    const auto dot = entry.name.find('.');
    if (dot == std::string::npos) continue;
    const auto suffix = entry.name.substr(dot);
    const auto ach = suffix.rfind(".ach");
    if (suffix != ".sav" && suffix != ".sav.sd" && suffix != ".sav.tmp" &&
        suffix != ".sav.bak" && suffix != ".sav.sd.tmp" &&
        (ach == std::string::npos || (suffix.substr(ach) != ".ach" && suffix.substr(ach) != ".ach.tmp"))) continue;
    if (!fs.remove((dir + "/" + entry.name).c_str())) return false;
  }
  return true;
}
}

bool eraseProfile() {
  return canEraseProfile() && eraseFiles(hal::fsCard(), directory()) && eraseFiles(hal::fsStorage(), directory());
}

void eraseAll() {
  for (bool card : {false, true})
    for (int i = 0; i < Profiles::limit; ++i)
      eraseFiles(volumes::disk(card), Profiles::key("/saves", i));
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
