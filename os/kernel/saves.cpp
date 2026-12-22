#include "kernel/volumes.h"
#include "kernel/saves.h"
#include "kernel/settings.h"
#include "kernel/devmode.h"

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
// Version 2 uses u32 counts and lengths. All integers are little-endian.

hal::Sem *g_lock = nullptr;
bool g_mounted = false;
bool g_transient = false;
hal::Fs *g_volume = nullptr;
std::string g_id;  // empty: no game open
std::string g_path, g_stage;
FILE *g_writer = nullptr;
uint32_t g_remaining = 0;

struct Lock {
  Lock() { hal::semTake(g_lock, hal::kForever); }
  ~Lock() { hal::semGive(g_lock); }
};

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
  uint32_t left = 0;

  bool open() {
    if (!g_volume || !g_volume->mounted()) return false;
    errno = 0;
    file.reset(g_volume->openRead(g_path.c_str()));
    if (!file) return errno == ENOENT;
    auto *f = file.get();
    if (fseek(f, 0, SEEK_END) || (end = ftell(f)) < 5 || fseek(f, 0, SEEK_SET)) return false;
    char header[5];
    if (fread(header, 1, sizeof header, f) != sizeof header || memcmp(header, "ARCS", 4)) return false;
    if (header[4] == 1) {
      file.reset();  // Retired format: start with an empty archive.
      return true;
    }
    return header[4] == 2 && getNumber(f, 4, left);
  }

  // 1: record positioned at its payload, 0: end, -1: invalid/incomplete file.
  int next(ArcSaveEntry &entry) {
    auto *f = file.get();
    if (!left) return !f || ftell(f) == end ? 0 : -1;
    --left;
    const int n = fgetc(f);
    if (n <= 0 || n > ARC_SAVE_NAME_MAX || fread(entry.name, 1, n, f) != size_t(n) ||
        memchr(entry.name, 0, n) || !getNumber(f, 4, entry.size)) return -1;
    entry.name[n] = 0;
    const long pos = ftell(f);
    return pos >= 0 && pos <= end && entry.size <= uint64_t(end - pos) ? 1 : -1;
  }

  bool skip(uint32_t size) { return fseek(file.get(), long(size), SEEK_CUR) == 0; }
};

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
// unchanged records plus the new stream's header when writing.
// Returns 0 for a deletion of a missing entry (no stage), 1 for a ready stage.
int32_t rebuild(const char *name, bool deleting, uint32_t size, FILE *&stage) {
  uint64_t count = 0, payload = 0, names = 0;
  auto add = [&](size_t len, uint32_t bytes) { ++count; names += 1 + len; payload += bytes; };
  if (!deleting) add(strlen(name), size);
  bool removed = false;
  {
    Archive archive;
    if (!archive.open()) return ARC_SAVE_EIO;
    ArcSaveEntry entry{};
    for (int result; (result = archive.next(entry)) != 0;) {
      if (result < 0) return ARC_SAVE_EIO;
      if (!strcmp(name, entry.name)) removed = true;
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
    if (!strcmp(name, entry.name)) {
      if (!archive.skip(entry.size)) return ARC_SAVE_EIO;
    } else if (!putEntry(f, width, entry.name, entry.size) || !copyPayload(archive.file.get(), f, entry.size)) {
      return ARC_SAVE_EIO;
    }
  }
  if (!deleting && !putEntry(f, width, name, size)) {
    return ARC_SAVE_EIO;
  }
  stage = out.release();
  return 1;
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

// Saves of a developer's game stay inside the console: turning developer mode off erases
// them all, also while the card is out.
static hal::Fs &volumeOf(const char *id, const std::string &path) {
  return devmode::owns(id) ? hal::fsStorage() : volumes::target(volumes::Saves, path);
}

bool available(const char *id) {
  return volumeOf(id, directory() + "/" + id + ".sav").mounted();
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

void open(const char *game_id, bool transient) {
  Lock l;
  g_id = game_id;
  g_transient = transient;
  g_volume = nullptr;
  if (!g_transient) {
    g_path = directory() + "/" + game_id + ".sav";
    g_stage = g_path + ".tmp";
    g_volume = &volumeOf(game_id, g_path);
    g_volume->mkdir(directory().c_str());
    if (g_volume->exists(g_stage.c_str())) g_volume->remove(g_stage.c_str());
  }
}

void close() {
  Lock l;
  finishLocked(false);
  g_id.clear();
  g_volume = nullptr;
}

int32_t readNamed(const char *name, uint32_t offset, void *buf, uint32_t size) {
  if (!validName(name)) return ARC_SAVE_EBADNAME;
  if ((!buf && size) || size > INT32_MAX) return ARC_SAVE_EINVAL;
  Lock l;
  const auto status = namedStatus();
  if (status < 0) return status;
  return lookup(name, offset, buf, size);
}

int32_t listNamed(uint32_t index, ArcSaveEntry *entry) {
  if (!entry) return ARC_SAVE_EINVAL;
  Lock l;
  const auto status = namedStatus();
  if (status < 0) return status;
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

// Achievement files are private OS data.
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
  if (devmode::owns(g_id.c_str())) return 0;  // never in the profile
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

bool eraseStartingWith(const char *prefix) {
  auto &fs = hal::fsStorage();
  bool ok = true;
  for (int i = 0; i < Profiles::limit; ++i) {
    const auto dir = Profiles::key("/saves", i);
    for (const auto &e : fs.list(dir.c_str()))
      if (!e.name.compare(0, strlen(prefix), prefix)) ok &= fs.remove((dir + "/" + e.name).c_str());
  }
  return ok;
}

bool eraseGame(const char *game_id) {
  const std::string p = directory() + "/" + game_id + ".sav";
  auto &fs = volumeOf(game_id, p);
  return !fs.exists(p.c_str()) || volumes::remove(&fs == &hal::fsCard(), p);
}

uint32_t bytesFor(const char *game_id) {
  const std::string name = std::string(game_id) + ".sav";
  for (bool card : {false, true})
    for (auto &e : volumes::disk(card).list(directory().c_str()))
      if (e.name == name) return e.size;
  return 0;
}

}  // namespace arclet::saves
