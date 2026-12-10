#include "kernel/kernel.h"

#include <stdio.h>
#include <string.h>

#include <string>
#include <vector>

#include "boards/board.h"
#include "engine/api.h"
#include "engine/mixer.h"
#include "hal/hal.h"
#include "hal/ota.h"
#include "hal/storage.h"
#include "kernel/caps.h"
#include "kernel/input.h"
#include "kernel/library.h"
#include "kernel/loader/loader.h"
#include "kernel/network.h"
#include "kernel/runner.h"
#include "kernel/saves.h"
#include "kernel/settings.h"
#include "launcher/launcher.h"
#include "launcher/ui_text.h"

#ifndef ARCLET_BUILD_ID
#define ARCLET_BUILD_ID "dev"
#endif

namespace arclet::kernel {

namespace {

std::string g_message;  // shown by the launcher next time it opens
std::string g_launch;   // dev console: start this game

const char *kButtonNames[16] = {"UP", "DOWN", "LEFT", "RIGHT", "A", "B", "X", "Y",
                                "L1", "R1", "L2", "R2", "START", "SELECT", "L3", "R3"};

std::string missingText(const ArcManifest &m) {
  const caps::Missing miss = caps::check(m);
  std::string s;
  auto add = [&](const char *t) {
    if (!s.empty()) s += ", ";
    s += t;
  };
  if (miss.display) add(caps::current().display_class == ARC_DISPLAY_COLOR ? "mono display" : "colour display");
  for (int b = 0; b < 16; b++)
    if (miss.buttons & (1u << b)) add(kButtonNames[b]);
  if (miss.axes) add("analog stick");
  if (miss.features & ARC_FEAT_AUDIO) add("sound");
  if (miss.features & ARC_FEAT_NET) add("Wi-Fi");
  if (miss.features & ARC_FEAT_SD) add("microSD");
  if (miss.features & ARC_FEAT_RUMBLE) add("rumble");
  return s;
}

std::string titleOf(const ArcManifest &m) {
  if (settings::get().language == ARC_LANG_UK && m.title_uk[0]) return m.title_uk;
  return m.title_en[0] ? m.title_en : m.id;
}

void devCommand(int c);

class FirmwareHost : public launcher::LauncherHost {
 public:
  uint32_t navigation() override {
    for (int c; (c = hal::consoleRead()) >= 0;) devCommand(c);
    return input::navigation();  // input::update() already ran in next_frame()
  }

  int gameCount() override { return int(library::games().size()); }
  launcher::GameEntry game(int i) override {
    const library::Game &g = library::games()[size_t(i)];
    launcher::GameEntry e;
    e.id = g.id;
    e.title = titleOf(g.manifest);
    e.author = g.manifest.author;
    e.version = g.manifest.game_version;
    e.size = g.size;
    e.save_bytes = g.save_bytes;
    e.builtin = g.builtin;
    e.missing = missingText(g.manifest);
    return e;
  }
  bool deleteGame(const std::string &id) override {
    saves::eraseGame(id.c_str());
    return library::remove(id.c_str());
  }
  bool deleteSaves(const std::string &id) override {
    const bool ok = saves::eraseGame(id.c_str());
    library::scan();
    return ok;
  }
  std::string message() override { return g_message; }
  void clearMessage() override { g_message.clear(); }
  std::string launchRequest() override { return g_launch; }

  int setting(const char *key) override {
    const settings::Values &v = settings::get();
    if (!strcmp(key, "lang")) return v.language;
    if (!strcmp(key, "lang_set")) return v.language_chosen;
    if (!strcmp(key, "volume")) return v.volume;
    if (!strcmp(key, "bright")) return v.brightness;
    if (!strcmp(key, "theme")) return v.theme;
    return 0;
  }
  void setSetting(const char *key, int value) override {
    settings::Values &v = settings::get();
    if (!strcmp(key, "lang")) v.language = value;
    else if (!strcmp(key, "lang_set")) v.language_chosen = value != 0;
    else if (!strcmp(key, "volume")) {
      v.volume = value;
      settings::apply();
      engine::mixer::note(0, ARC_WAVE_SQUARE, 880, 12, 40);  // hear the new level
    } else if (!strcmp(key, "bright")) v.brightness = value;
    else if (!strcmp(key, "theme")) v.theme = value;
    settings::apply();
    settings::save();
  }
  int themeCount() override { return settings::themeCount(); }
  const char *themeName(int i) override { return settings::theme(i).name; }
  std::string lastGame() override { return settings::get().last_game; }
  void factoryReset() override {
    for (auto &g : library::games()) saves::eraseGame(g.id.c_str());
    settings::factoryReset();
    library::scan();
  }

  launcher::NetInfo net() override {
    const network::Status st = network::status();
    launcher::NetInfo n;
    switch (st.wifi) {
      case network::Wifi::Off: n.state = launcher::NetInfo::OFF; break;
      case network::Wifi::Connecting: n.state = launcher::NetInfo::CONNECTING; break;
      case network::Wifi::Connected: n.state = launcher::NetInfo::CONNECTED; break;
      case network::Wifi::Failed: n.state = launcher::NetInfo::FAILED; break;
    }
    n.ssid = st.ssid;
    n.ip = st.ip;
    n.saved = st.saved;
    n.scanning = st.scanning;
    for (auto &x : st.networks) n.networks.push_back({x.ssid, x.rssi, x.open});
    return n;
  }
  void netScan() override { network::scan(); }
  void netJoin(const std::string &ssid, const std::string &pass) override { network::join(ssid, pass); }
  void netForget() override { network::forget(); }
  launcher::UpdateInfo update() override {
    const network::Status st = network::status();
    launcher::UpdateInfo u;
    u.state = launcher::UpdateInfo::State(int(st.update));  // same order
    u.current = network::version();
    u.version = st.version;
    u.changes = settings::get().language == ARC_LANG_UK ? st.changes_uk : st.changes_en;
    u.error = st.error;
    u.progress = st.progress;
    return u;
  }
  void updateCheck() override { network::checkUpdate(); }
  void updateInstall() override { network::installUpdate(); }

  launcher::SystemInfo info() override {
    launcher::SystemInfo s;
    s.version = std::string(network::version()) + " (" + ARCLET_BUILD_ID + ")";
    s.board = boardDesc().name;
    s.chip = hal::chipName();
    s.storage_used = uint32_t(hal::fsStorage().usedBytes());
    s.storage_total = uint32_t(hal::fsStorage().totalBytes());
    s.games_used = uint32_t(hal::fsGames().usedBytes());
    s.games_total = uint32_t(hal::fsGames().totalBytes());
    s.ram_free = hal::memInfo().data_free;
    s.color = caps::current().display_class == ARC_DISPLAY_COLOR;
    return s;
  }
  int battery() override { return hal::batteryPercent(); }
} g_host;

void printMemory(const char *when) {
  const hal::MemInfo m = hal::memInfo();
  hal::log("[memory] %s: exec free %u, DRAM free %u, largest DRAM block %u\n", when, unsigned(m.exec_free),
           unsigned(m.data_free), unsigned(m.data_largest));
}

void verifyAll() {
  for (auto &g : library::games()) {
    std::vector<uint8_t> buf;
    size_t size = 0;
    const uint8_t *img = library::image(g, buf, size);
    if (!img) continue;
    loader::Info info;
    const uint32_t t0 = hal::micros();
    loader::Error e = loader::verify(img, size, caps::displayModes(), info);
    hal::log("[verify] %s: %s, signer %s, %u us\n", g.id.c_str(), loader::errorName(e),
             info.signer ? info.signer : "-", unsigned(hal::micros() - t0));
    std::vector<uint8_t> copy(img, img + size);
    copy[size / 2] ^= 0x01;
    e = loader::verify(copy.data(), copy.size(), caps::displayModes(), info);
    hal::log("[verify] %s with one bit flipped: %s\n", g.id.c_str(), loader::errorName(e));
  }
}

// Reads the rest of a console line (after a command letter).
std::string consoleLine() {
  std::string s;
  for (uint32_t t0 = hal::millis(); hal::millis() - t0 < 2000;) {
    const int c = hal::consoleRead();
    if (c < 0) {
      hal::delayMs(5);
      continue;
    }
    if (c == '\n' || c == '\r') break;
    s += char(c);
  }
  return s;
}

// Serial dev console in the launcher. U D L R A B = press for 150 ms; 0-9 start game n;
// v = verify signatures, l = list saves, m = memory, c = capabilities,
// w = network status, @<url> = where to look for system updates (@ alone = default).
void devCommand(int c) {
  const char *keys = "UDLRAB";
  for (int i = 0; keys[i]; i++)
    if (c == keys[i]) input::inject(1u << i, 150);
  if (c >= '0' && c <= '9' && size_t(c - '0') < library::games().size()) g_launch = library::games()[c - '0'].id;
  if (c == 'v') verifyAll();
  if (c == 'l') saves::list();
  if (c == 'm') printMemory("now");
  if (c == 'w') {
    const network::Status st = network::status();
    hal::log("[net] wifi %d '%s' %s, %u networks seen; update %d %s %s; url %s\n", int(st.wifi), st.ssid.c_str(),
             st.ip.c_str(), unsigned(st.networks.size()), int(st.update), st.version.c_str(), st.error.c_str(),
             network::updateUrl().c_str());
  }
  if (c == '@') {
    network::setUpdateUrl(consoleLine());
    hal::log("[update] url %s\n", network::updateUrl().c_str());
  }
  if (c == 'c') {
    const ArcCaps &k = caps::current();
    hal::log("[caps] display %s %ux%u, buttons %04x, axes %u, audio %u, arch %u, ram %u\n",
             k.display_class == ARC_DISPLAY_COLOR ? "colour" : "mono", k.display_w, k.display_h,
             unsigned(k.buttons), k.axes, k.audio, k.arch, unsigned(k.ram_free));
  }
}

void launch(const std::string &id) {
  const library::Game *g = library::find(id.c_str());
  if (!g) return;
  const std::string title = titleOf(g->manifest);
  const int lang = settings::get().language;
  std::vector<uint8_t> buf;
  size_t size = 0;
  const uint8_t *img = library::image(*g, buf, size);
  network::pause();  // the radio's RAM goes to the game (spec 4.5)
  printMemory("before load");
  loader::Module m;
  const uint32_t t0 = hal::micros();
  const loader::Error err = img ? loader::load(img, size, m, caps::displayModes()) : loader::Error::Truncated;
  const uint32_t t1 = hal::micros();
  std::vector<uint8_t>().swap(buf);  // the image is copied into RAM now
  if (err != loader::Error::None) {
    hal::log("[loader] %s: %s\n", id.c_str(), loader::errorName(err));
    g_message = title + " " + launcher::uiText(lang, launcher::S_LOAD_FAILED) + "\n" + loader::errorName(err);
    network::resume();
    return;
  }
  hal::log("[loader] '%s' %u B image: text %u B @%p, data+bss %u B @%p, loaded in %u us\n", m.name,
           unsigned(size), unsigned(m.text_size), m.text, unsigned(m.data_size + m.bss_size), m.data,
           unsigned(t1 - t0));
  hal::log("[loader] v%u.%u.%u, %s\n", unsigned(m.info.manifest.game_version >> 16),
           unsigned(m.info.manifest.game_version >> 8 & 0xFF), unsigned(m.info.manifest.game_version & 0xFF),
           m.info.signer ? m.info.signer : "UNSIGNED (developer mode)");
  settings::get().last_game = id;
  settings::save();
  printMemory("game loaded");
  const int code = runner::run(m);
  loader::unload(m);
  hal::log("[loader] game exited with code %d\n", code);
  printMemory("after unload");
  network::resume();
  library::scan();  // save sizes changed
  while (input::update(), input::held()) hal::delayMs(10);  // wait until HOME buttons are released
}

// The self-check of a fresh update: the display works, files are there, a game loads.
bool healthy() {
  bool ok = board().display != nullptr && hal::fsStorage().mounted();
  for (auto &g : library::games()) {
    if (!g.builtin) continue;
    std::vector<uint8_t> buf;
    size_t size = 0;
    const uint8_t *img = library::image(g, buf, size);
    loader::Module m;
    const loader::Error e = img ? loader::load(img, size, m, caps::displayModes()) : loader::Error::Truncated;
    if (e == loader::Error::None) loader::unload(m);
    hal::log("[update] self-check: display %s, files %s, '%s' loads: %s\n", board().display ? "ok" : "MISSING",
             hal::fsStorage().mounted() ? "ok" : "MISSING", g.id.c_str(), loader::errorName(e));
    ok = ok && e == loader::Error::None;
    break;
  }
  return ok;
}

}  // namespace

void setup() {
  hal::delayMs(100);
  const BoardDesc &d = boardDesc();
  hal::log("\nArclet OS (%s) -- board %s, %s, %u KB flash\n", ARCLET_BUILD_ID, d.name, hal::chipName(),
           unsigned(hal::flashSize() / 1024));
  boardInit();
  if (!board().display) hal::log("[display] display did not start\n");
  input::begin();
  hal::fsBegin();
  saves::begin();
  settings::load();
  hal::audioBegin(d.audio);
  settings::apply();
  if (const char *crashed = hal::crashTake()) {
    hal::log("[crash] '%s' crashed during the previous run; it is not started automatically\n", crashed);
    library::scan();
    const library::Game *g = library::find(crashed);
    g_message = (g ? titleOf(g->manifest) : std::string(crashed)) + " " +
                launcher::uiText(settings::get().language, launcher::S_CRASHED);
  }
  library::scan();
  runner::bindEngine();
  hal::log("[library] %u games\n", unsigned(library::games().size()));

  // A fresh system update proves itself before it is kept (spec 8.1).
  const network::Boot boot = network::afterBoot(hal::ota::pending() ? healthy() : true);
  const int lang = settings::get().language;
  if (boot == network::Boot::Updated) {
    char b[120];
    snprintf(b, sizeof b, launcher::uiText(lang, launcher::S_UPDATED), network::version());
    g_message = b;
  } else if (boot == network::Boot::RolledBack) {
    g_message = launcher::uiText(lang, launcher::S_ROLLED_BACK);
  }
  hal::log("Arclet %s, %s\n", network::version(), hal::ota::runningSlot());
  network::begin();
  printMemory("boot");
}

void loop() {
  if (!input::anyInput()) {  // "buttons: none" and no gamepad yet (spec 6.3)
    static bool told = false;
    if (!told) {
      hal::log("[input] this board has no buttons: connect a gamepad (Bluetooth pairing arrives in Phase 6)\n");
      told = true;
    }
    engine::beginGame();
    launcher::showText(&engine::api(), g_host, "Arclet",
                       launcher::uiText(settings::get().language, launcher::S_CONNECT_GAMEPAD));
    for (int c; (c = hal::consoleRead()) >= 0;) devCommand(c);
    hal::delayMs(100);
    if (g_launch.empty()) return;
  } else {
    engine::beginGame();
    const std::string id = launcher::run(&engine::api(), g_host);
    if (g_launch.empty()) g_launch = id;
  }
  engine::endGame();  // frees the launcher's canvas before the game needs RAM
  const std::string id = g_launch;
  g_launch.clear();
  hal::log("[launcher] start %s\n", id.c_str());
  launch(id);
}

}  // namespace arclet::kernel
