#include "identity.h"
#include "kernel/loader/sha512.h"
// Exercise the firmware's settings and save code without an ESP32.
#include <cassert>
#include <cerrno>
#include "kernel/volumes.h"
#include <map>
#include <cstring>
#include <memory>
#include "kernel/j2me.h"
#include "kernel/loader/loader.h"
#include "boards/board.h"
#include "hal/storage.h"
#include "kernel/saves.h"
#include "kernel/settings.h"
#include "kernel/caps.h"
#include "kernel/devmode.h"
#include "kernel/library.h"

namespace arclet {
namespace online {
std::vector<std::string> erased;
void eraseContent(const char *id) { erased.push_back(id); }
}
Board &board() { static Board b; return b; }
namespace engine::mixer { void setVolume(uint8_t) {} }
namespace hal {
uint32_t millis() { return 0; }
Arch arch() { return kArchXtensaEsp32; }
void log(const char *, ...) {}
Sem *mutexNew() { return nullptr; }
bool semTake(Sem *, uint32_t) { return true; }
void semGive(Sem *) {}

namespace kv {
std::map<std::string, std::string> values;
int32_t getInt(const char *k, int32_t fallback) { return values.count(k) ? std::stoi(values.at(k)) : fallback; }
void setInt(const char *k, int32_t v) { values[k] = std::to_string(v); }
std::string getStr(const char *k, const char *fallback) {
  return values.count(k) ? values.at(k) : fallback;
}
bool failPrefWrites=false;
bool setStrConfirmed(const char *k,const char *v){if(failPrefWrites) return false;setStr(k,v);return true;}
void setStr(const char *k, const char *v) { values[k] = v; }
void clearAll() { values.clear(); }
}  // namespace kv

struct Storage final : Fs {
  std::map<std::string, std::vector<uint8_t>> files;
  std::map<std::string, std::string> stages;
  unsigned writes = 0;
  bool noSpace = false;
  bool failPublish = false;
  bool ready = true;
  ~Storage() override {
    for (const auto &stage : stages) std::remove(stage.second.c_str());
  }
  bool mounted() override { return ready; }
  bool exists(const char *p) override { return ready && (files.count(p) || stages.count(p)); }
  bool read(const char *p, std::vector<uint8_t> &out) override {
    if (!exists(p)) return false;
    out = files.at(p);
    return true;
  }
  bool writeAtomic(const char *p, const void *data, size_t n) override {
    ++writes;
    auto bytes = static_cast<const uint8_t *>(data);
    files[p].assign(bytes, bytes + n);
    return true;
  }
  bool renameFile(const char *from, const char *to) override {
    if (failPublish || !exists(from)) return false;
    const auto stage = stages.find(from);
    if (stage != stages.end()) {
      std::unique_ptr<FILE, decltype(&fclose)> f(fopen(stage->second.c_str(), "rb"), fclose);
      assert(f && !fseek(f.get(), 0, SEEK_END));
      const long size = ftell(f.get());
      assert(size >= 0 && !fseek(f.get(), 0, SEEK_SET));
      auto &data = files[to];
      data.resize(size);
      assert(fread(data.data(), 1, data.size(), f.get()) == data.size());
      return remove(from);
    }
    files[to] = files.at(from);
    return remove(from);
  }
  bool remove(const char *p) override {
    auto stage = stages.find(p);
    if (stage != stages.end()) {
      std::remove(stage->second.c_str());
      stages.erase(stage);
      return true;
    }
    return files.erase(p);
  }
  std::vector<Entry> list(const char *dir) override {
    const std::string prefix = std::string(dir) + "/";
    std::vector<Entry> entries;
    for (auto &[path, data] : files)
      if (path.find(prefix) == 0) entries.push_back({path.substr(prefix.size()), uint32_t(data.size())});
    return entries;
  }
  void mkdir(const char *) override {}
  uint64_t usedBytes() override { return 0; }
  uint64_t totalBytes() override { return 65536; }
  int32_t readAt(const char *p, uint32_t pos, void *out, uint32_t n) override {
    if (!exists(p) || pos + n > files[p].size()) return -1;
    memcpy(out, files[p].data() + pos, n);
    return n;
  }
  FILE *openStage(const char *path) override {
    const char *temp = getenv("TMPDIR");
    std::string tmp = std::string(temp ? temp : "/tmp") + "/arclet-save-test-XXXXXX";
    if (!ready || noSpace) return nullptr;
    remove(path);
    const int fd = mkstemp(tmp.data());
    assert(fd >= 0);
    stages[path] = tmp;
    return fdopen(fd, "w+b");
  }
  FILE *openRead(const char *p) override {
    if (!exists(p)) {
      errno = ready ? ENOENT : EIO;
      return nullptr;
    }
    auto *f = tmpfile();
    assert(f && fwrite(files[p].data(), 1, files[p].size(), f) == files[p].size());
    return f;
  }
  bool writeStreamAtomic(const char *p, size_t n, Source read, void *ctx) override {
    std::vector<uint8_t> data(n);
    if (!read(ctx, data.data(), n)) return false;
    files[p] = data;
    return true;
  }
} storage;
Fs &fsStorage() { return storage; }
Storage card;
Fs &fsCard() { return card; }
}  // namespace hal
namespace loader {
bool builtinApp = false;
bool peek(const uint8_t *, size_t size, ArcManifest &out) {
  if (size == 1) {
    std::strcpy(out.id, "panel");
    out.kind = ARC_KIND_SYSTEM;
    out.game_version = 2;
    return builtinApp;
  }
  std::strcpy(out.id, "native");
  out.game_version = 2;
  return true;
}
bool hasManifest(const ArcHeader &header, size_t size) {
  return header.magic == ARC_MAGIC && header.manifest_offset + sizeof(ArcManifest) <= size;
}
bool checkManifest(ArcManifest &manifest) { return manifest.magic == ARC_MANIFEST_MAGIC; }
uint32_t systemVersion() { return 0x000200; }  // the real one: loader_test
Error checkSystem(const uint8_t *block, size_t size, uint32_t &permissions) {  // the real one: loader_test
  if (size < sizeof(ArcSystemManifest)) return Error::BadHeader;
  ArcSystemManifest manifest;
  memcpy(&manifest, block, sizeof manifest);
  permissions = manifest.permissions;
  return manifest.permissions & ~uint32_t(ARC_PERM_ALL) ? Error::NeedsSystem : Error::None;
}
}  // namespace loader
namespace caps {
static uint16_t anyInterface(uint16_t id) { return (id >= 1 && id <= 16) || id == 64 ? ARC_VERSION(1, id == ARC_IF_AUDIO ? 2 : id == ARC_IF_ONLINE) : 0; }
loader::Console console() {
  loader::Console c;
  c.arch = uint8_t(hal::arch());
  c.os = loader::systemVersion();
  c.interface = anyInterface;
  c.panel = ARC_PANEL_MONO;
  c.width = 128;
  c.height = 64;
  c.formats = 1u << ARC_CANVAS_INDEX4 | 1u << ARC_CANVAS_INDEX8;
  c.buttons = 0xFFFF;
  return c;
}
bool color() { return false; }
}  // namespace caps
#ifndef ARCLET_TEST_JAVA_INSTALL
namespace imported {
std::vector<uint8_t> icon(const library::Game &) { return {}; }
void removeIcon(const library::Game &) {}
void scan(std::vector<library::Game> &out) {
  if (!hal::storage.exists("/games/java.j2p")) return;
  auto &g = out.emplace_back();
  g.runtime = Runtime::JavaMe;
  g.id = "java";
  g.path = "/games/java.j2p";
}
}  // namespace imported
#endif
}  // namespace arclet

#include "cloud_test.inc"
using namespace arclet;

static void testNamedSaves() {
  const char *path = "/saves/named.sav";
  // The retired archive is ignored and replaced on the first successful write.
  hal::storage.files[path] = {'A','R','C','S',1,1,3,'r','m','s',1,0,42};
  saves::open("named");
  uint8_t chunk[256];
  assert(saves::readNamed("rms", 0, chunk, 1) == ARC_SAVE_ENOTFOUND);
  assert(saves::beginNamed("rms", 1) == 0 && saves::appendNamed("r", 1) == 1 && saves::finishNamed(1) == 0);
  constexpr unsigned pieces = 280;
  assert(saves::beginNamed("world", pieces * sizeof chunk) == 0);
  assert(saves::beginNamed("another", 0) == ARC_SAVE_EBUSY);
  assert(saves::readNamed("world", 0, chunk, 1) == ARC_SAVE_ENOTFOUND);
  for (unsigned i = 0; i < pieces; ++i) {
    memset(chunk, i, sizeof chunk);
    assert(saves::appendNamed(chunk, sizeof chunk) == sizeof chunk);
  }
  assert(saves::finishNamed(1) == 0);
  for (int i = 0; i < 260; ++i) {
    const auto name = std::to_string(i);
    assert(saves::beginNamed(name.c_str(), 0) == 0 && saves::finishNamed(1) == 0);
  }
  saves::close();
  assert(hal::storage.files.at(path)[4] == 2);
  settings::selectPlayer(1);
  saves::open("named");
  ArcSaveEntry entry{};
  assert(saves::listNamed(0, &entry) == 0);
  saves::close();
  settings::selectPlayer(0);
  saves::open("named");
  assert(saves::readNamed("rms", 0, chunk, 1) == 1 && chunk[0] == 'r');
  assert(saves::listNamed(261, &entry) == 1 && saves::listNamed(262, &entry) == 0);
  assert(saves::readNamed("world", 255, chunk, 3) == 3 && chunk[0] == 0 && chunk[1] == 1 && chunk[2] == 1);
  assert(saves::readNamed("world", pieces * sizeof chunk, chunk, 1) == 0);
  const auto old = hal::storage.files.at(path);
  hal::storage.noSpace = true;
  assert(saves::beginNamed("world", 1) == ARC_SAVE_EIO);
  hal::storage.noSpace = false;
  assert(saves::beginNamed("world", 2) == 0 && saves::appendNamed("x", 1) == 1);
  assert(saves::finishNamed(1) == ARC_SAVE_EINVAL && hal::storage.files.at(path) == old);
  assert(saves::beginNamed("world", 1) == 0 && saves::appendNamed("x", 1) == 1);
  hal::storage.failPublish = true;
  assert(saves::finishNamed(1) == ARC_SAVE_EIO && hal::storage.files.at(path) == old);
  hal::storage.failPublish = false;
  assert(saves::beginNamed("world", 1) == 0 && saves::appendNamed("x", 1) == 1);
  saves::close();
  assert(hal::storage.files.at(path) == old && !hal::storage.exists("/saves/named.sav.tmp"));
  saves::open("named");
  assert(saves::deleteNamed("world") == 1 && saves::deleteNamed("world") == 0);
  for (int i = 0; i < 260; ++i) assert(saves::deleteNamed(std::to_string(i).c_str()) == 1);
  saves::close();
  kernel::cloud::Save cloud;
  assert(hal::storage.files.at(path)[4] == 2 && cloud.load("named") && !cloud.hash.empty());
  assert(saves::eraseGame("named"));
  puts("ok   named saves: 70 KiB stream, 262 names, profiles, retired archive reset, rollback and Cloud");
}

static void writeSave(const char *key, const void *data, uint32_t size) {
  assert(saves::beginNamed(key, size) == 0);
  assert(saves::appendNamed(data, size) == size);
  assert(saves::finishNamed(1) == 0);
}

static void testInstalledAbi() {
  ArcHeader header{};
  header.magic = ARC_MAGIC;
  header.format_version = ARC_FORMAT_VERSION;
  header.manifest_offset = sizeof header;
  header.manifest_size = sizeof(ArcManifest);
  header.segment_offset = sizeof header + sizeof(ArcManifest);
  header.segment_count = 1;
  ArcManifest manifest{};
  manifest.magic = ARC_MANIFEST_MAGIC;
  manifest.version = ARC_FORMAT_VERSION;
  manifest.size = sizeof manifest;
  manifest.panels = 0xFF;
  manifest.canvas_formats = 0xFF;
  manifest.kind = ARC_KIND_SYSTEM;
  strcpy(manifest.id, "store");
  ArcSegment segment{};
  segment.arch = ARC_ARCH_XTENSA_ESP32;
  const char *path = "/apps/store.arc";
  auto &file = hal::storage.files[path];
  file.resize(header.segment_offset + sizeof segment);
  memcpy(file.data(), &header, sizeof header);
  memcpy(file.data() + header.manifest_offset, &manifest, sizeof manifest);
  memcpy(file.data() + header.segment_offset, &segment, sizeof segment);
  library::scan();
  assert(!library::find("store"));
  segment.abi_major = ARC_ABI_MAJOR;
  segment.abi_minor = ARC_ABI_MINOR;
  memcpy(file.data() + header.segment_offset, &segment, sizeof segment);
  library::scan();
  assert(!library::find("store"));  // right ABI is insufficient without an explicit permissions block
  header.manifest_size += sizeof(ArcSystemManifest);
  header.segment_offset += sizeof(ArcSystemManifest);
  file.assign(header.segment_offset + sizeof segment, 0);
  memcpy(file.data() + header.manifest_offset, &manifest, sizeof manifest);
  constexpr ArcSystemManifest permissions{ARC_SYSTEM_MANIFEST_MAGIC, sizeof(ArcSystemManifest), 0, 0, 0x000200};
  memcpy(file.data(), &header, sizeof header);
  memcpy(file.data() + header.manifest_offset + sizeof manifest, &permissions, sizeof permissions);
  memcpy(file.data() + header.segment_offset, &segment, sizeof segment);
  library::scan();
  assert(library::find("store"));

  // Legacy/USB package with no art. Backfill is limited to installed games.
  auto &fs = hal::storage;
  const std::string art = "/" + std::string(341, 'A') + "==";
  const char *game = "/games/demo.arc", *sidecar = "/store/demo.ico";
  library::cacheIcon("demo", art);
  assert(!fs.exists(sidecar));
  manifest.kind = ARC_KIND_GAME;
  strcpy(manifest.id, "demo");
  memcpy(file.data() + header.manifest_offset, &manifest, sizeof manifest);
  fs.files[game] = file;
  library::scan();
  assert(library::find("demo") && library::icon("demo").empty());
  library::cacheIcon("demo", art);
  const auto writes = fs.writes;
  assert(fs.files.at(sidecar).size() == 260);
  library::cacheIcon("demo", art);
  assert(fs.writes == writes);
  library::scan();  // reopen offline
  const auto pixels = library::icon("demo");
  assert(pixels.size() == 256 && pixels.front() == 252 && pixels.back() == 0);
  library::cacheIcon("demo", "broken");
  assert(library::icon("demo") == pixels);
  fs.files[sidecar][1] ^= 1;
  assert(library::icon("demo").empty());
  library::cacheIcon("demo", art);
  fs.files[sidecar].resize(200);
  assert(library::icon("demo").empty());
  library::cacheIcon("demo", art);
  library::cacheIcon("demo", "");
  assert(!fs.exists(sidecar));
  library::cacheIcon("demo", art);
  assert(volumes::move(false, game, file.size()));
  library::moveIcon("demo", false);
  library::scan();
  assert(!fs.exists(sidecar) && library::icon("demo") == pixels);
  library::cacheIcon("demo", "A/" + std::string(340, 'A'));
  assert(library::icon("demo") != pixels && library::icon("demo").size() == 256);
  assert(library::remove("demo") && !hal::card.exists(sidecar));
  hal::storage.remove(path);
}

// Developer mode: its games stand next to the Store's with their own saves, are seen only while
// it is on, and turning it off takes exactly them away, also after a power cut.
static void testDeveloperMode() {
  auto &fs = hal::storage;
  const auto files = fs.files;
  const auto values = hal::kv::values;
  ArcHeader header{};
  header.magic = ARC_MAGIC;
  header.format_version = ARC_FORMAT_VERSION;
  header.manifest_offset = sizeof header;
  header.manifest_size = sizeof(ArcManifest);
  header.segment_offset = header.manifest_offset + header.manifest_size;
  header.segment_count = 1;
  ArcManifest manifest{};
  manifest.magic = ARC_MANIFEST_MAGIC;
  manifest.version = ARC_FORMAT_VERSION;
  manifest.size = sizeof manifest;
  manifest.panels = 0xFF;
  manifest.canvas_formats = 0xFF;
  manifest.kind = ARC_KIND_GAME;
  strcpy(manifest.id, "demo");
  ArcSegment segment{};
  segment.arch = ARC_ARCH_XTENSA_ESP32;
  segment.abi_major = ARC_ABI_MAJOR, segment.abi_minor = ARC_ABI_MINOR;
  std::vector<uint8_t> file(header.segment_offset + sizeof segment);
  memcpy(file.data(), &header, sizeof header);
  memcpy(file.data() + header.manifest_offset, &manifest, sizeof manifest);
  memcpy(file.data() + header.segment_offset, &segment, sizeof segment);
  fs.files["/games/demo.arc"] = file;
  fs.files["/saves/demo.sav"] = {1};
  assert(!devmode::on());
  assert(devmode::enable() && devmode::on());
  const auto develop = [&] {
    fs.files[devmode::pathOf("demo")] = file;
    manifest.kind = ARC_KIND_SYSTEM;  // never as a developer's package
    auto app = file;
    memcpy(app.data() + header.manifest_offset, &manifest, sizeof manifest);
    manifest.kind = ARC_KIND_GAME;
    fs.files[devmode::pathOf("app")] = app;
    fs.files["/saves/dev.demo.sav"] = {1, 2};
    fs.files["/saves2/dev.demo.sav.bak"] = {1};
    auto &v = settings::get();
    v.net_allowed = ",demo,dev.demo,snake,";
    v.last_game = "dev.demo";
    settings::save();
    library::scan();
  };
  develop();
  const auto *g = library::find("dev.demo");
  assert(g && g->developer && g->save_bytes == 2 && !library::find("dev.app"));
  assert(library::find("demo") && !library::find("demo")->developer);
  hal::kv::setInt("dev_mode", 0);  // off: not even listed
  library::scan();
  assert(!library::find("dev.demo") && library::find("demo"));
  hal::kv::setInt("dev_mode", 1);

  const auto clean = [&] {
    library::scan();
    for (const auto &[path, data] : fs.files) assert(path.find("/dev/") && path.find("dev.") == std::string::npos);
    assert(library::find("demo") && fs.exists("/games/demo.arc") && fs.exists("/saves/demo.sav"));
    assert(settings::get().net_allowed == ",demo,snake," && settings::get().last_game.empty());
    assert(!devmode::on() && hal::kv::getInt("dev_mode", -1) == 0);
  };
  assert(devmode::disable());
  clean();
  assert(online::erased.size() == 2);

  assert(devmode::enable());
  develop();
  fs.ready = false;  // the clean-up cannot finish: neither on nor forgotten
  assert(!devmode::disable() && !devmode::on());
  fs.ready = true;
  devmode::begin();  // the next start
  clean();

  // Saves of a developer's game never go to the card, which may be out when the mode ends.
  hal::card.ready = true;
  assert(volumes::setDefault(volumes::Saves, true));
  saves::open("dev.demo");
  writeSave("level", "7", 1);
  assert(saves::achievement("win", "Winner", 1, 1) == 0);
  saves::close();
  for (const auto &[path, data] : hal::card.files) assert(path.find("dev.") == std::string::npos);
  assert(saves::awards().empty());
  fs.files = files;
  hal::kv::values = values;
  settings::load();
  library::scan();
  puts("ok   developer mode: separate games and saves, clean-up after a power cut");
}

// A system app built into the firmware: a newer copy from the catalog replaces it, an older
// one or one this OS cannot run does not, and nothing removes the built-in one.
static void testBuiltinApp() {
  loader::builtinApp = true;
  library::scan();
  assert(library::find("panel") && library::find("panel")->builtin);
  const char *path = "/apps/panel.arc";
  constexpr size_t kBlock = sizeof(ArcSystemManifest);
  for (int block : {0, 1, 2}) {  // missing, valid, unsupported
    for (uint32_t version : {1u, 2u, 3u}) {  // built in: 2
      ArcHeader header{};
      header.magic = ARC_MAGIC;
  header.format_version = ARC_FORMAT_VERSION;
      header.manifest_offset = sizeof header;
      header.manifest_size = sizeof(ArcManifest) + (block ? kBlock : 0);
      header.segment_offset = header.manifest_offset + header.manifest_size;
      header.segment_count = 1;
      ArcManifest manifest{};
      manifest.magic = ARC_MANIFEST_MAGIC;
      manifest.version = ARC_FORMAT_VERSION;
      manifest.size = sizeof manifest;
      manifest.panels = 0xFF;
      manifest.canvas_formats = 0xFF;
      manifest.kind = ARC_KIND_SYSTEM;
      manifest.game_version = version;
      strcpy(manifest.id, "panel");
      ArcSegment segment{};
      segment.arch = ARC_ARCH_XTENSA_ESP32;
      segment.abi_major = ARC_ABI_MAJOR;
      segment.abi_minor = ARC_ABI_MINOR;
      auto &file = hal::storage.files[path];
      file.assign(header.segment_offset + sizeof segment, 0);
      memcpy(file.data(), &header, sizeof header);
      memcpy(file.data() + header.manifest_offset, &manifest, sizeof manifest);
      if (block) {
        const ArcSystemManifest permissions{ARC_SYSTEM_MANIFEST_MAGIC, kBlock, 0,
                                            block == 2 ? 1u << 31 : 0, 0x000200};
        memcpy(file.data() + header.manifest_offset + sizeof manifest, &permissions, sizeof permissions);
      }
      memcpy(file.data() + header.segment_offset, &segment, sizeof segment);
      library::scan();
      const auto *g = library::find("panel");
      const bool installed = block == 1 && version >= 2;
      assert(g && g->builtin == !installed && g->manifest.game_version == (installed ? version : 2));
    }
  }
  assert(!library::remove("panel") && library::find("panel"));
  hal::storage.remove(path);
  loader::builtinApp = false;
  library::scan();
  puts("ok   built-in system app: newer copies replace it, unfit ones do not, it cannot be removed");
}

int main() {
  saves::begin();
  hal::kv::setStr("last", "native");
  hal::kv::setStr("player2", "Alice");
  settings::load();
  auto &p = settings::get().players;
  assert(p.count == 2 && p.active == 0 && p.names[1] == "Alice");
  kernel::testCloud();
  testNamedSaves();
  testInstalledAbi();
  testDeveloperMode();
  testBuiltinApp();
  saves::open("private", true);
  assert(saves::beginNamed("test", 2) == ARC_SAVE_EIO);
  assert(saves::achievement("win","Win",1,1)<0);
  saves::close();
  assert(!hal::storage.exists("/saves/private.sav"));
  assert(!p.available(0, "Alice") && !p.available(2, "") && !p.available(2, " "));
  assert(p.available(2, "Bob") && !p.available(Profiles::limit, "Bob"));

  for (auto key : {"progress", "#E", "rms"}) {
    settings::selectPlayer(0);
    saves::open("native");
    const uint8_t original = 42;
    writeSave(key, &original, 1);
    saves::close();
    settings::selectPlayer(1);
    assert(!saves::bytesFor("native"));
    saves::open("native");
    uint8_t value = 99;
    assert(saves::readNamed(key, 0, &value, 1) == ARC_SAVE_ENOTFOUND);
    writeSave(key, &value, 1);
    saves::close();
    settings::get().last_game = "second";
    settings::save();
    settings::load();
    assert(settings::get().last_game == "native" && saves::bytesFor("native"));
    saves::open("native");
    assert(saves::readNamed(key, 0, &value, 1) == 1 && value == 42);
    saves::close();
    settings::selectPlayer(1);
    assert(settings::get().last_game == "second");
    saves::open("native");
    assert(saves::readNamed(key, 0, &value, 1) == 1 && value == 99);
    saves::close();
    assert(saves::eraseGame("native") && !saves::bytesFor("native"));
    assert(hal::storage.exists("/saves/native.sav"));
  }
  // An installed copy wins over the built-in one unless the system brought a newer version.
  {
    ArcHeader header{};
    header.magic = ARC_MAGIC;
    header.format_version = ARC_FORMAT_VERSION;
    header.manifest_offset = sizeof header;
    header.manifest_size = sizeof(ArcManifest);
    header.segment_offset = sizeof header + sizeof(ArcManifest);
    header.segment_count = 1;
    ArcManifest manifest{};
    manifest.magic = ARC_MANIFEST_MAGIC;
    manifest.version = ARC_FORMAT_VERSION;
    manifest.size = sizeof manifest;
    manifest.panels = 0xFF;
    manifest.canvas_formats = 0xFF;
    strcpy(manifest.id, "native");
    ArcSegment segment{};
    segment.arch = ARC_ARCH_XTENSA_ESP32;
    segment.abi_major = ARC_ABI_MAJOR;
    segment.abi_minor = ARC_ABI_MINOR;
    for (uint32_t version : {1u, 2u, 3u}) {  // built in: 2
      manifest.game_version = version;
      auto &file = hal::storage.files["/games/native.arc"];
      file.resize(header.segment_offset + sizeof segment);
      memcpy(file.data(), &header, sizeof header);
      memcpy(file.data() + header.manifest_offset, &manifest, sizeof manifest);
      memcpy(file.data() + header.segment_offset, &segment, sizeof segment);
      library::scan();
      const auto *g = library::find("native");
      assert(g && g->builtin == (version < 2) && g->manifest.game_version == std::max(version, 2u));
      assert(library::games().size() == 1);
    }
    hal::storage.remove("/games/native.arc");
  }
  // Remove and reinstall a built-in game and an imported Java suite.
  hal::storage.files["/games/java.j2p"] = {1};
  for (int i : {0, 1}) {
    settings::selectPlayer(i);
    for (auto id : {"native", "java"}) {
      saves::open(id);
      writeSave(id[0] == 'j' ? "rms" : "progress", &i, sizeof i);
      saves::close();
    }
  }
  library::scan();
  assert(library::remove("native") && library::remove("java"));
  assert(library::games().empty());
  hal::storage.files["/games/java.j2p"] = {1};
  library::restoreBuiltins();
  for (int i : {0, 1}) {
    settings::selectPlayer(i);
    library::scan();
    assert(library::games().size() == 2);
    for (auto &game : library::games()) {
      assert(game.save_bytes > 0);
      saves::open(game.id.c_str());
      int value = -1;
      assert(saves::readNamed(game.importedGame() ? "rms" : "progress", 0, &value, sizeof value) == sizeof value && value == i);
      saves::close();
    }
  }
  hal::storage.files["/saves2/uninstalled.sav"] = {1};
  saves::eraseAll();
  settings::factoryReset();
  settings::load();
  assert(hal::storage.files.size() == 1 && p.count == 1 && p.active == 0);
  using namespace volumes;
  {
    const std::string path="/games/web-test.arc";
    hal::Fs *dst=nullptr;
    assert(!selectInstall(Games,path,Destination::SD,dst) && dst==&hal::card);
    assert(!selectInstall(Games,path,Destination::Internal,dst) && dst==&hal::storage);
    assert(selectInstall(Games,path,Destination::Invalid,dst));
    hal::card.ready=false;
    assert(selectInstall(Games,path,Destination::SD,dst) && !dst);
    hal::card.ready=true;
    hal::card.files[path]={1};
    assert(selectInstall(Games,path,Destination::Internal,dst) && !dst);
    assert(!selectInstall(Games,path,Destination::SD,dst));
    assert(setGamePolicy(GamePolicy::Ask)); // preserve existing volume when updating under Ask
    assert(!selectInstall(Games,path,Destination::DeviceDefault,dst) && dst==&hal::card);
    hal::Fs *fresh=nullptr;
    assert(std::string(selectInstall(Games,"/games/new.arc",Destination::DeviceDefault,fresh))=="choose storage" && !fresh);
    assert(!selectInstall(Games,"/games/new.arc",Destination::SD,fresh) && fresh==&hal::card && gamePolicy()==GamePolicy::Ask);
    assert(setGamePolicy(GamePolicy::Internal));
    assert(capacity(*dst,65536-8192).empty());
    assert(capacity(*dst,65536-8192+1)=="need:1");
    assert(capacity(*dst,128u<<20)=="need:134160384");
    hal::card.files.erase(path);
  }
  assert(setDefault(Games, true) && !prefersCard(Saves) && !prefersCard(Apps));
  for (auto path : {"/games/java.j2p", "/games/demo.arc", "/apps/j2me.arc", "/saves/test.sav"}) {
    auto data = std::vector<uint8_t>(1025, 37);
    hal::storage.files[path] = data;
    assert(!move(false, path, 65536) && !move(false, path, 10));
    assert(move(false, path, data.size()));
    assert(hal::card.files.at(path) == data && !hal::storage.exists(path));
    hal::card.ready = false;
    if (path[1] == 's') assert(!saves::available("test"));
    assert(!setDefault(Apps, true) && !move(true, path, data.size()));
    hal::card.ready = true;
    hal::storage.files[path] = {2};
    assert(!move(true, path, data.size()));
    hal::storage.remove(path);
    assert(move(true, path, data.size()) && hal::storage.files.at(path) == data);
    assert(&target(Games, path) == &hal::storage);
  }
  saves::open("snake");
  assert(saves::achievement("win", "Winner", 5, 2) == 0);
  auto sent = saves::awards(true).at(0);
  assert(saves::achievement("win", "Winner", 5, 5) == 1);
  assert(saves::achievement("win", "Winner", 5, 5) == 0);
  saves::close();
  sent.dirty = false;
  assert(saves::acknowledge(sent, sent));
  auto done = saves::awards(true).at(0);
  assert(done.progress == 5);
  assert(!saves::acknowledge(done, {}) && saves::awards(true).empty());
  hal::kv::setStr("player3", "Kate");
  settings::load();
  assert(p.count == 2 && p.slotAt(1) == 2 && p.vacant() == 1 && !p.available(1, "Kate"));
  settings::selectPlayer(2);
  assert(saves::awards().empty());
  assert(saves::acknowledge({}, sent));
  settings::selectPlayer(0);
  hal::storage.files["/saves/test.sav.sd"] = {1};
  hal::card.ready = false;
  assert(!saves::canEraseProfile());
  hal::card.ready = true;
  hal::card.files["/saves/test.sav"] = {1};
  assert(saves::canEraseProfile() && saves::eraseProfile());
  assert(!hal::card.exists("/saves/test.sav") && saves::awards().empty());
  hal::kv::setStr("player", "\x02");
  settings::load();
  assert(p.active == 2 && p.count == 1 && p.vacant() == 0);
  assert(saves::awards().at(0).progress == 2);
  puts("ok   offline unlock, delayed sync, sparse slots and profile deletion");
  puts("ok   Flash/SD defaults, conflicts, moves, absent card");
  puts("ok   offline profiles, installed ABI, EEPROM, Java RMS, Continue, reset");
}
