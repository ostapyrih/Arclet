#include "identity.h"
#include "kernel/loader/sha512.h"
// Exercise the firmware's settings and save code without an ESP32.
#include <cassert>
#include "kernel/volumes.h"
#include <map>
#include <cstring>
#include "kernel/j2me.h"
#include "kernel/loader/loader.h"
#include "boards/board.h"
#include "hal/storage.h"
#include "kernel/saves.h"
#include "kernel/settings.h"

namespace arclet {
Board &board() { static Board b; return b; }
namespace engine::mixer { void setVolume(uint8_t) {} }
namespace hal {
uint32_t millis() { return 0; }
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
void setStr(const char *k, const char *v) { values[k] = v; }
void clearAll() { values.clear(); }
}  // namespace kv

struct Storage final : Fs {
  std::map<std::string, std::vector<uint8_t>> files;
  bool ready = true;
  bool mounted() override { return ready; }
  bool exists(const char *p) override { return ready && files.count(p); }
  bool read(const char *p, std::vector<uint8_t> &out) override {
    if (!exists(p)) return false;
    out = files.at(p);
    return true;
  }
  bool writeAtomic(const char *p, const void *data, size_t n) override {
    auto bytes = static_cast<const uint8_t *>(data);
    files[p].assign(bytes, bytes + n);
    return true;
  }
  bool renameFile(const char *from, const char *to) override {
    if (!exists(from)) return false;
    files[to] = files.at(from);
    return remove(from);
  }
  bool remove(const char *p) override { return files.erase(p); }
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
  FILE *openStage(const char *) override { return nullptr; }
  FILE *openRead(const char *p) override {
    if (!exists(p)) return nullptr;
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
bool peek(const uint8_t *, size_t, ArcManifest &out) {
  std::strcpy(out.id, "native");
  return true;
}
bool hasManifest(const ArcHeader &, size_t) { return false; }
bool checkManifest(ArcManifest &) { return false; }
}  // namespace loader
namespace j2me_host {
void scan(std::vector<library::Game> &out) {
  if (!hal::storage.exists("/games/java.j2p")) return;
  auto &g = out.emplace_back();
  g.java = true;
  g.id = "java";
  g.path = "/games/java.j2p";
}
}  // namespace j2me_host
}  // namespace arclet

#include "cloud_test.inc"
using namespace arclet;

int main() {
  saves::begin();
  hal::kv::setStr("last", "native");
  hal::kv::setStr("player2", "Alice");
  settings::load();
  auto &p = settings::get().players;
  assert(p.count == 2 && p.active == 0 && p.names[1] == "Alice");
  kernel::testCloud();
  saves::open("private",4096,true);
  assert(saves::set("test","ok",2)==2);
  assert(saves::achievement("win","Win",1,1)<0);
  saves::close();
  assert(!hal::storage.exists("/saves/private.sav"));
  assert(!p.available(0, "Alice") && !p.available(2, "") && !p.available(2, " "));
  assert(p.available(2, "Bob") && !p.available(Profiles::limit, "Bob"));

  for (auto key : {"#0", "#E", "rms"}) {
    // Pre-upgrade ARCS file with one named record.
    auto &file = hal::storage.files["/saves/native.sav"];
    std::string name(key);
    file = {'A','R','C','S',1,1,uint8_t(name.size())};
    file.insert(file.end(), name.begin(), name.end());
    file.insert(file.end(), {1,0,42});
    settings::selectPlayer(1);
    assert(!saves::bytesFor("native"));
    saves::open("native");
    uint8_t value = 99;
    assert(saves::get(key, &value, 1) == 0);
    assert(saves::set(key, &value, 1) == 1);
    saves::close();
    settings::get().last_game = "second";
    settings::save();
    assert(saves::migrateGame("native", "new"));
    settings::load();
    assert(settings::get().last_game == "native" && saves::bytesFor("native"));
    saves::open("native");
    assert(saves::get(key, &value, 1) == 1 && value == 42);
    saves::close();
    settings::selectPlayer(1);
    assert(settings::get().last_game == "second");
    saves::open("new");
    assert(saves::get(key, &value, 1) == 1 && value == 99);
    saves::close();
    assert(saves::eraseGame("new") && !saves::bytesFor("new"));
    assert(hal::storage.exists("/saves/native.sav"));
  }
  // Remove and reinstall a built-in game and an imported Java suite.
  hal::storage.files["/games/java.j2p"] = {1};
  for (int i : {0, 1}) {
    settings::selectPlayer(i);
    for (auto id : {"native", "java"}) {
      saves::open(id);
      assert(saves::set(id[0] == 'j' ? "rms" : "#0", &i, sizeof i) == sizeof i);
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
      assert(saves::get(game.java ? "rms" : "#0", &value, sizeof value) == sizeof value && value == i);
      saves::close();
    }
  }
  hal::storage.files["/saves2/uninstalled.sav"] = {1};
  saves::eraseAll();
  settings::factoryReset();
  settings::load();
  assert(hal::storage.files.size() == 1 && p.count == 1 && p.active == 0);
  using namespace volumes;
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
  puts("ok   offline profiles, legacy slots, EEPROM, Java RMS, Continue, reset");
}
