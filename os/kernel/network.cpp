#include "kernel/network.h"

#include <stdio.h>
#include <string.h>

#include <vector>

#include "hal/hal.h"
#include "hal/net.h"
#include "hal/ota.h"
#include "hal/storage.h"
#include "kernel/loader/sha512.h"
#include "kernel/update/manifest.h"

#ifndef ARCLET_VERSION
#define ARCLET_VERSION "0.0.0"
#endif
#ifndef ARCLET_BOARD_ID
#define ARCLET_BOARD_ID "unknown"
#endif
#ifndef ARCLET_PARTITIONS
#define ARCLET_PARTITIONS "unknown"
#endif

namespace arclet::network {

namespace {
const char *kDefaultUrl = "https://github.com/ostapyrih/Arclet/releases/latest/download/firmware.json";
constexpr uint32_t kConnectTimeoutMs = 20000, kRetryMs = 60000, kTimeWaitMs = 15000;
constexpr size_t kManifestMax = 16 * 1024;

hal::Sem *g_lock = nullptr;
Status g_st;  // guarded by g_lock

// requests from the launcher (guarded by g_lock)
std::string g_join_ssid, g_join_pass;
bool g_want_scan = false, g_want_join = false, g_want_forget = false, g_paused = false, g_want_check = false, g_want_install = false;

// task-only state
uint32_t g_connect_started = 0, g_failed_at = 0;
bool g_radio = false, g_time_requested = false, g_auto_checked = false;
update::Release g_release;
bool g_release_ok = false;

struct Locked {
  Locked() { hal::semTake(g_lock, hal::kForever); }
  ~Locked() { hal::semGive(g_lock); }
};

template <class F>
void edit(F f) {
  Locked l;
  f(g_st);
}

void radioOff() {
  if (g_radio) hal::net::stop();
  g_radio = false;
  g_time_requested = false;
  edit([](Status &s) {
    s.wifi = Wifi::Off;
    s.ip.clear();
  });
}

void join(const std::string &ssid, const std::string &pass) {
  hal::net::connect(ssid.c_str(), pass.c_str());
  g_radio = true;
  g_connect_started = hal::millis();
  edit([&](Status &s) {
    s.ssid = ssid;
    s.wifi = Wifi::Connecting;
  });
}

// ---- downloads

struct Buffer {
  std::string data;
};
bool toBuffer(void *ctx, const uint8_t *d, size_t n) {
  auto *b = static_cast<Buffer *>(ctx);
  if (b->data.size() + n > kManifestMax) return false;
  b->data.append(reinterpret_cast<const char *>(d), n);
  return true;
}

bool waitForTime() {
  const uint32_t t0 = hal::millis();
  while (!hal::net::timeValid() && hal::millis() - t0 < kTimeWaitMs) hal::delayMs(100);
  return hal::net::timeValid();
}

void fail(const std::string &why) {
  hal::log("[update] %s\n", why.c_str());
  edit([&](Status &s) {
    s.update = Update::Failed;
    s.error = why;
  });
}

void doCheck() {
  edit([](Status &s) {
    s.update = Update::Checking;
    s.error.clear();
  });
  g_release_ok = false;
  if (hal::net::state() != hal::net::State::Connected) return fail("no Wi-Fi");
  if (!waitForTime()) return fail("no network time (SNTP)");
  const std::string url = updateUrl();
  Buffer manifest, sig;
  int st = hal::net::httpGet(url.c_str(), toBuffer, &manifest);
  if (st != 200) return fail("manifest download: " + std::to_string(st));
  st = hal::net::httpGet((url + ".sig").c_str(), toBuffer, &sig);
  if (st != 200) return fail("signature download: " + std::to_string(st));
  const std::vector<uint8_t> sigv(sig.data.begin(), sig.data.end());
  const update::Check c = update::checkManifest(manifest.data, sigv, url, ARCLET_BOARD_ID, ARCLET_PARTITIONS,
                                                update::parseVersion(ARCLET_VERSION), g_release);
  hal::log("[update] %s: %s %s (%s)\n", url.c_str(), g_release.version_text.c_str(), update::checkName(c),
           g_release.signer.c_str());
  if (c == update::Check::NotNewer) {
    edit([](Status &s) { s.update = Update::UpToDate; });
    return;
  }
  if (c != update::Check::Ok) return fail(update::checkName(c));
  if (g_release.size > hal::ota::slotSize()) return fail("the new system does not fit its slot");
  g_release_ok = true;
  edit([](Status &s) {
    s.update = Update::Available;
    s.version = g_release.version_text;
    s.changes_en = g_release.changes_en;
    s.changes_uk = g_release.changes_uk;
  });
}

struct Writer {
  Sha512 hash;
  uint32_t got = 0, total = 0;
  bool ok = true;
};
bool toSlot(void *ctx, const uint8_t *d, size_t n) {
  auto *w = static_cast<Writer *>(ctx);
  if (w->got + n > w->total || !hal::ota::write(d, n)) return w->ok = false;
  w->hash.update(d, n);
  w->got += uint32_t(n);
  const int pct = int(uint64_t(w->got) * 100 / w->total);
  edit([&](Status &s) { s.progress = pct; });
  return true;
}

void doInstall() {
  if (!g_release_ok) return fail("check for updates first");
  edit([](Status &s) {
    s.update = Update::Downloading;
    s.progress = 0;
  });
  if (!hal::ota::begin(g_release.size)) return fail("cannot prepare the update slot");
  Writer w;
  w.total = g_release.size;
  w.hash.init();
  hal::log("[update] downloading %s (%u B) into the other slot\n", g_release.url.c_str(), unsigned(w.total));
  const int st = hal::net::httpGet(g_release.url.c_str(), toSlot, &w);
  uint8_t digest[64];
  w.hash.final(digest);
  if (st != 200 || !w.ok || w.got != w.total) {
    hal::ota::abort();
    return fail("download: " + std::to_string(st) + ", " + std::to_string(w.got) + " of " + std::to_string(w.total));
  }
  if (memcmp(digest, g_release.sha512, 64)) {
    hal::ota::abort();
    return fail("the downloaded system does not match its manifest (SHA-512)");
  }
  if (!hal::ota::end() || !hal::ota::activate()) return fail("the new system was refused by the chip");
  hal::kv::setStr("upd_from", ARCLET_VERSION);
  hal::log("[update] %s installed, restarting\n", g_release.version_text.c_str());
  edit([](Status &s) { s.update = Update::Restarting; });
  hal::delayMs(1500);  // the launcher shows "restarting"
  hal::reboot();
}

// ---- the task

void step() {
  bool want_scan, want_join, want_forget, paused, want_check, want_install;
  std::string join_ssid, join_pass;
  {
    Locked l;
    want_scan = g_want_scan;
    want_join = g_want_join;
    want_forget = g_want_forget;
    paused = g_paused;
    want_check = g_want_check;
    want_install = g_want_install;
    join_ssid.swap(g_join_ssid);
    join_pass.swap(g_join_pass);
    g_want_scan = g_want_join = g_want_forget = g_want_check = g_want_install = false;
  }
  if (want_forget) {
    hal::kv::setStr("wifi_ssid", "");
    hal::kv::setStr("wifi_pass", "");
    radioOff();
    edit([](Status &s) {
      s.saved = false;
      s.ssid.clear();
    });
  }
  if (paused) {
    if (g_radio) radioOff();
    return;
  }
  if (want_scan) {
    std::vector<hal::net::Seen> seen = hal::net::scan();
    g_radio = true;
    std::vector<Network> nets;
    for (auto &x : seen) nets.push_back({x.ssid, x.rssi, x.open});
    hal::log("[net] %u networks in range\n", unsigned(nets.size()));
    edit([&](Status &s) {
      s.networks = nets;
      s.scanning = false;
    });
  }
  if (want_join) {
    hal::log("[net] joining '%s'\n", join_ssid.c_str());
    hal::kv::setStr("wifi_ssid", join_ssid.c_str());
    hal::kv::setStr("wifi_pass", join_pass.c_str());
    join_pass.assign(join_pass.size(), '\0');
    if (g_radio) hal::net::stop();
    g_radio = false;
    g_failed_at = 0;
    g_time_requested = false;
    edit([](Status &s) {
      s.saved = true;
      s.wifi = Wifi::Off;
    });
  }

  // join the saved network
  const std::string saved = hal::kv::getStr("wifi_ssid", "");
  if (!g_radio && !saved.empty() && (!g_failed_at || hal::millis() - g_failed_at > kRetryMs)) {
    g_failed_at = 0;
    join(saved, hal::kv::getStr("wifi_pass", ""));
  }
  if (!g_radio) return;

  const hal::net::State ns = hal::net::state();
  if (ns == hal::net::State::Connected) {
    const std::string ip = hal::net::ip();
    bool was;
    {
      Locked l;
      was = g_st.wifi == Wifi::Connected;
      g_st.ip = ip;
      g_st.wifi = Wifi::Connected;
    }
    if (!was) hal::log("[net] connected to '%s', %s\n", saved.c_str(), ip.c_str());
    if (!g_time_requested) {
      hal::net::timeSync();
      g_time_requested = true;
    }
    if (!g_auto_checked) {  // spec 8.1: check once after joining
      g_auto_checked = true;
      want_check = true;
    }
  } else if (g_connect_started && hal::millis() - g_connect_started > kConnectTimeoutMs) {
    hal::log("[net] could not join '%s'\n", saved.c_str());
    g_connect_started = 0;
    hal::net::stop();
    g_radio = false;
    g_failed_at = hal::millis();
    edit([&](Status &s) { s.wifi = Wifi::Failed; });
  }

  if (want_check) doCheck();
  if (want_install) doInstall();
}

void task(void *) {
  for (;;) {
    step();
    hal::delayMs(100);
  }
}
}  // namespace

const char *version() { return ARCLET_VERSION; }

std::string updateUrl() { return hal::kv::getStr("upd_url", kDefaultUrl); }
void setUpdateUrl(const std::string &url) { hal::kv::setStr("upd_url", url.empty() ? kDefaultUrl : url.c_str()); }

void begin() {
  g_lock = hal::mutexNew();
  g_st.saved = !hal::kv::getStr("wifi_ssid", "").empty();
  g_st.ssid = hal::kv::getStr("wifi_ssid", "");
  hal::taskSpawn("network", task, nullptr, 12 * 1024, 2, hal::kCoreSystem);
}

Status status() {
  Locked l;
  return g_st;
}

void scan() {
  Locked l;
  g_want_scan = true;
  g_st.scanning = true;
}
void join(const std::string &ssid, const std::string &pass) {
  Locked l;
  g_join_ssid = ssid;
  g_join_pass = pass;
  g_want_join = true;
  g_st.wifi = Wifi::Connecting;
  g_st.ssid = ssid;
}
void forget() {
  Locked l;
  g_want_forget = true;
}
void pause() {
  {
    Locked l;
    g_paused = true;
  }
  // wait until the task has switched the radio off: the game gets that RAM
  for (int i = 0; i < 50 && status().wifi != Wifi::Off; i++) hal::delayMs(20);
}
void resume() {
  Locked l;
  g_paused = false;
}
void checkUpdate() {
  Locked l;
  g_want_check = true;
  g_st.update = Update::Checking;
}
void installUpdate() {
  Locked l;
  g_want_install = true;
  g_st.update = Update::Downloading;
  g_st.progress = 0;
}

Boot afterBoot(bool healthy) {
  if (hal::ota::pending()) {
    if (!healthy) {
      hal::log("[update] self-check failed: going back to the previous system\n");
      hal::ota::rollback();  // reboots
    }
    hal::ota::confirm();
    hal::log("[update] self-check passed: %s is kept (%s)\n", ARCLET_VERSION, hal::ota::runningSlot());
    hal::kv::setStr("upd_from", "");
    return Boot::Updated;
  }
  // An update that never confirmed itself: the bootloader brought this version back.
  if (!hal::kv::getStr("upd_from", "").empty()) {
    hal::kv::setStr("upd_from", "");
    hal::log("[update] the new system did not start: %s is back\n", ARCLET_VERSION);
    return Boot::RolledBack;
  }
  return Boot::Normal;
}

}  // namespace arclet::network
