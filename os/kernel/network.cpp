#include <arclet/render3d.h>
#include "kernel/store/install_storage.h"
#include "kernel/import_registry.h"
#include "kernel/network.h"
#include "kernel/library.h"
#include "kernel/arclet_network.h"
#include "kernel/cloud_database_wire.h"
#include "profiles.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <string_view>
#include <atomic>
#include <vector>

#include "hal/hal.h"
#include "hal/net.h"
#include "hal/ota.h"
#include "hal/storage.h"
#include "kernel/caps.h"
#include "kernel/loader/loader.h"
#include "kernel/loader/sha512.h"
#include "kernel/update/manifest.h"
#include "kernel/netdiag.h"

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
#if defined(ARCLET_STUDIO_S3)
const char *kDefaultUrl = "https://github.com/ostapyrih/Arclet/releases/latest/download/firmware-studio-s3.json";
constexpr char kPreviousStudioUrl[] = "https://github.com/ostapyrih/Arclet/releases/download/studio-s3/firmware.json";
constexpr char kPhysicalDefaultUrl[] = "https://github.com/ostapyrih/Arclet/releases/latest/download/firmware.json";
#else
const char *kDefaultUrl = "https://github.com/ostapyrih/Arclet/releases/latest/download/firmware.json";
#endif
constexpr uint32_t kConnectTimeoutMs = 20000, kRetryMs = 5000, kTimeWaitMs = 30000;
const char *kDefaultStoreUrl = "https://ostapyrih.github.io/Arclet-Store/v1/index.json";
constexpr size_t kManifestMax = 16 * 1024, kSigMax = 256;
constexpr char kGameStage[] = "/.store-download.tmp";

std::string configuredNetwork() {
#if defined(ARCLET_STUDIO_S3)
  // The host provides an open, private virtual Ethernet link. A missing setting
  // is first boot; an explicitly saved empty SSID (Forget) must remain offline.
  return hal::kv::getStr("wifi_ssid", "Arclet Studio NAT");
#else
  return hal::kv::getStr("wifi_ssid", "");
#endif
}

bool validUpdateUrl(const std::string &url) {
  size_t host;
  if (url.compare(0, 8, "https://") == 0) host = 8;
  else if (url.compare(0, 7, "http://") == 0) host = 7;
  else return false;
  return url.size() > host && url.find_first_of("/?#", host) != host &&
         std::all_of(url.begin() + host, url.end(), [](unsigned char c) { return c > ' ' && c < 127; });
}

hal::Sem *g_lock = nullptr;
hal::Sem *g_step_lock = nullptr;  // serializes network work and handing its RAM back to a game
Status g_st;  // guarded by g_lock

// requests from the launcher (guarded by g_lock)
std::string g_join_ssid, g_join_pass;
bool g_want_scan = false, g_want_join = false, g_want_forget = false, g_paused = false, g_want_check = false, g_want_install = false;
bool g_want_store = false;
uint32_t g_page_request = 0, g_page_token = 0, g_detail_token = 0;
std::string g_detail_request, g_remote_request;
store::Index g_store_index, g_browse_index;
std::string g_store_index_url, g_browse_index_url;
std::string g_want_game;
volumes::Destination g_game_destination = volumes::Destination::DeviceDefault;

// Best-effort observation only, never used to admit or reschedule work.
#if defined(ARCLET_STUDIO_S3)
std::atomic<bool> g_install_trace_pending{false};
std::atomic<uint32_t> g_install_trace_since{0};
bool g_install_trace_wait_sent = false;
netdiag::TraceGate g_install_trace_heartbeat, g_install_trace_block;
#endif
enum class InstallBlock {
  Paused = 1, GameService = 2, Database = 3, Seat = 4,
  Identity = 5, Sync = 6, Update = 7, NoRadio = 8, Catalog = 9, Detail = 10,
};

void noteInstallBlock(InstallBlock reason) {
#if defined(ARCLET_STUDIO_S3)
  if (g_install_trace_pending.load(std::memory_order_acquire) &&
      g_install_trace_block.sample(netdiag::start(), int(reason), 5000))
    netdiag::end("system_store", "blocked", g_install_trace_since.load(std::memory_order_relaxed), int(reason));
#else
  (void)reason;
#endif
}


// task-only state
uint32_t g_connect_started = 0, g_failed_at = 0, g_time_requested_at = 0;
bool g_retry_pending = false;
Service service;
// One modal request at a time. HTTPS runs on the network worker, not the UI stack.
enum class IdState { Idle, Queued, Busy, Done };
IdState idState = IdState::Idle;
bool idAbandoned = false;
int idSlot;
identity::Request idRequest(identity::Op::Me);
identity::Reply idResult;
// Separate mailbox so a background poll never consumes a login response.
IdState syncState = IdState::Idle;
int syncSlot;
identity::Request syncRequest(identity::Op::Sync);
identity::Reply syncResult;
bool g_radio = false, g_time_requested = false;
// On first getting network time, fetch the catalog before checking for updates.
enum class InitialSync { Catalog, Update, Done };
InitialSync g_initial_sync = InitialSync::Catalog;
update::Release g_release;
bool g_release_ok = false;

struct Locked {
  Locked() { if (g_lock) hal::semTake(g_lock, hal::kForever); }
  ~Locked() { if (g_lock) hal::semGive(g_lock); }
};

template <class F>
void edit(F f) {
  Locked l;
  f(g_st);
}

void radioOff(bool for_game = false) {
  if (for_game) service.suspend();
  else service.disconnect();
  if (g_radio) hal::net::stop();
  g_radio = false;
  g_retry_pending = false;
  g_time_requested = false;
  edit([](Status &s) {
    s.wifi = Wifi::Off;
    s.page_catalog.reset(); s.detail.reset(); s.page = s.pages = 0; ++s.page_epoch;
    s.catalog.reset();
    s.ip.clear();
  });
}

void join(const std::string &ssid, const std::string &pass, bool use_recent_scan = false) {
  hal::net::connect(ssid.c_str(), pass.c_str(), use_recent_scan);
  g_radio = true;
  g_connect_started = hal::millis();
  edit([&](Status &s) {
    s.ssid = ssid;
    s.wifi = Wifi::Connecting;
  });
}

// Called from the sole network worker at background I/O boundaries. The UI
// never manipulates a transport handle. Scope/seat handoff keeps precedence.
bool storePendingLocked() {
  return g_want_store || !g_want_game.empty() || !g_detail_request.empty() || !g_remote_request.empty();
}
bool backgroundMustYield();

// ---- downloads

struct Buffer {
  std::string data;
  size_t max = kManifestMax;
};
bool toBuffer(void *ctx, const uint8_t *d, size_t n) {
  auto *b = static_cast<Buffer *>(ctx);
  if (b->data.size() + n > b->max) return false;
  b->data.append(reinterpret_cast<const char *>(d), n);
  return true;
}

// Two requests to SNTP, then our server is asked as well: some networks block SNTP.
uint8_t g_time_asks = 0;
void askTime() {
  hal::net::timeSync();
  if (g_time_asks < 2) ++g_time_asks;
  else if (hal::net::timeFromServer(ARCLET_NETWORK_URL "/healthz")) hal::log("[net] time from Arclet Network\n");
}

bool waitForTime() {
  const uint32_t t0 = hal::millis();
  const bool had = hal::net::timeValid();
  if (!had) netdiag::event("time", "sntp_wait", 0);
  // The first SNTP request right after joining is often lost, and lwIP asks again only
  // after 15 s: ask again sooner.
  uint32_t next_ask = 3000;
  while (!hal::net::timeValid() && hal::millis() - t0 < kTimeWaitMs) {
    {
      Locked l;
      if (g_paused) return false;
    }
    hal::delayMs(100);
    if (hal::millis() - t0 > next_ask) {
      askTime();
      next_ask = hal::millis() - t0 + 5000;
    }
  }
  if (!had && hal::net::timeValid()) hal::log("[net] network time after %u ms\n", unsigned(hal::millis() - t0));
  const bool ready = hal::net::timeValid();
  if (!had) netdiag::end("time", ready ? "sntp_ready" : "sntp_timeout", t0, ready ? 0 : -1);
  return ready;
}

void fail(const std::string &why) {
  hal::log("[update] %s\n", why.c_str());
  edit([&](Status &s) {
    s.update = Update::Failed;
    s.error = why;
  });
}

// Short id of a system image (the start of its SHA-512) to remember one that did not start.
std::string imageId(const uint8_t *sha512) {
  char hex[17];
  for (int i = 0; i < 8; i++) snprintf(hex + 2 * i, 3, "%02x", sha512[i]);
  return hex;
}

void doCheck(bool background = false) {
  // A manual check may wait for SNTP; automatic work must not hold Store
  // if the clock became invalid between background admission and this call.
  if (background && !hal::net::timeValid()) { g_initial_sync = InitialSync::Update; return; }
  Update previous = Update::Idle;
  std::string previousError;
  edit([&](Status &s) {
    previous = s.update;
    if (background) previousError.swap(s.error);
    s.update = Update::Checking;
    s.error.clear();
  });
  const bool was_ok = g_release_ok;
  g_release_ok = false;
  auto get = [&](const std::string &path, Buffer &out) {
    if (!background) return hal::net::httpGet(path.c_str(), toBuffer, &out);
    int status = hal::net::backgroundGet(path.c_str(), toBuffer, &out, backgroundMustYield, true);
    if (status == hal::net::kYieldToForeground) {
      // Read-only auto check, not an initiated firmware install. Retry later
      // from byte zero; no partial manifest or signature can be accepted.
      g_release_ok = was_ok;
      g_initial_sync = InitialSync::Update;
      Locked lock;
      if (!g_want_check && !g_want_install) {
        g_st.update = previous;
        g_st.error.swap(previousError);
      }
    }
    return status;
  };
  if (hal::net::state() != hal::net::State::Connected) return fail("no Wi-Fi");
  if (!background && !waitForTime()) return fail("no network time (SNTP)");
  const std::string url = updateUrl();
  Buffer manifest, sig;
  int st = get(url, manifest);
  if (st == hal::net::kYieldToForeground) return;
  if (st != 200) return fail("manifest download: " + std::to_string(st));
  st = get(url + ".sig", sig);
  if (st == hal::net::kYieldToForeground) return;
  if (st != 200) return fail("signature download: " + std::to_string(st));
  const std::vector<uint8_t> sigv(sig.data.begin(), sig.data.end());
  const update::Check c = update::checkManifest(manifest.data, sigv, url, ARCLET_BOARD_ID, ARCLET_PARTITIONS,
                                                update::parseVersion(ARCLET_VERSION), g_release);
  hal::log("[update] %s: %s %s (%s)\n", url.c_str(), g_release.version_text.c_str(), update::checkName(c),
           g_release.signer.c_str());
  // An image that already failed its self-check here is not offered again (spec 8.1).
  const bool failed_before = c == update::Check::Ok && imageId(g_release.sha512) == hal::kv::getStr("upd_bad", "");
  if (failed_before) hal::log("[update] %s did not start on this console before: not offered\n", g_release.version_text.c_str());
  if (c == update::Check::NotNewer || failed_before) {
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
  hal::kv::setStr("upd_to", imageId(g_release.sha512).c_str());
  hal::log("[update] %s installed, restarting\n", g_release.version_text.c_str());
  edit([](Status &s) { s.update = Update::Restarting; });
  hal::delayMs(1500);  // the launcher shows "restarting"
  hal::reboot();
}


// ---- store (spec 7.1)

void storeFail(const std::string &why) {
  hal::log("[store] %s\n", why.c_str());
  edit([&](Status &s) {
    s.store_error = why;
    if (!s.catalog && !s.page_catalog) s.store = Store::Failed;
    else s.store = Store::Ready;
  });
}

// Called by the serialized network worker (or the dev URL setter while holding
// its step lock). Once a signed response is explicitly rejected, cached
// metadata must not turn a subsequent Install into success for an old revision.
void invalidateStoreSnapshot() {
  g_store_index = {}; g_browse_index = {};
  g_store_index_url.clear(); g_browse_index_url.clear();
  edit([](Status &s) {
    s.catalog.reset(); s.page_catalog.reset(); s.detail.reset(); s.remote_detail.reset();
    s.page = s.pages = 0; ++s.page_epoch;
    s.store = Store::Failed;
  });
}

bool validStoreIndex(const std::string &url) {
  constexpr std::string_view suffix = "/v1/index.json";
  return validUpdateUrl(url) && url.compare(0, 8, "https://") == 0 &&
         url.find_first_of("?#@\\") == std::string::npos && url.size() > suffix.size() &&
         url.compare(url.size()-suffix.size(), suffix.size(), suffix) == 0;
}

// Package URLs must remain under the Store site that authenticated the index.
// Reject encoded separators and traversal; allow percent-encoded file names.
bool storeAsset(const std::string &index_url, const std::string &url) {
  if (!validStoreIndex(index_url) || url.size() > 512) return false;
  const auto base = index_url.substr(0, index_url.size() - std::string_view("v1/index.json").size());
  if (url.size() <= base.size() || url.compare(0, base.size(), base) != 0) return false;
  auto hexDigit = [](unsigned char ch) -> int {
    if (ch >= '0' && ch <= '9') return ch - '0';
    ch |= 32;
    return ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : -1;
  };
  std::string segment;
  for (size_t i = base.size(); i <= url.size(); ++i) {
    if (i == url.size() || url[i] == '/') {
      if (segment.empty() || segment == "." || segment == "..") return false;
      segment.clear();
      continue;
    }
    unsigned char ch = url[i];
    if (ch == '%') {
      if (i + 2 >= url.size()) return false;
      const int hi = hexDigit(url[i + 1]), lo = hexDigit(url[i + 2]);
      if (hi < 0 || lo < 0) return false;
      ch = static_cast<unsigned char>((hi << 4) | lo);
      i += 2;
    }
    if (ch <= ' ' || ch == 127 || ch == '/' || ch == '\\' || ch == '?' || ch == '#') return false;
    segment += char(ch);
  }
  return true;
}

template<class Parse>
bool storeGet(const std::string &url, size_t limit, Parse parse) {
  Buffer json, sig;
  json.max = limit;
  sig.max = kSigMax;
  const std::string sig_url = url + ".sig";
  const auto status = hal::net::httpGetPair({url.c_str(), toBuffer, &json}, {sig_url.c_str(), toBuffer, &sig});
  if (status.first != 200 || status.second != 200) {
    // A transient disconnect/5xx doesn't revoke a previously verified snapshot.
    const auto rejected = [](int code) { return code == -6 || (code >= 300 && code < 500 && code != 429); };
    if (rejected(status.first) || rejected(status.second)) invalidateStoreSnapshot();
    return false;
  }
  if (parse(json.data, std::vector<uint8_t>(sig.data.begin(), sig.data.end())) == store::Check::Ok) return true;
  invalidateStoreSnapshot();
  return false;
}

std::string storePrefix(const std::string &url, const store::Index &index) {
  const size_t slash = url.rfind('/');
  return url.substr(0, slash + 1) + index.revision + "/";
}

bool fetchIndex(store::Index &out, std::string &out_url) {
  const auto url = storeUrl();
  // Mirrors may change the origin, not select a different wire contract.
  if (!validStoreIndex(url)) { invalidateStoreSnapshot(); return false; }
  store::Index candidate;
  if (!storeGet(url, 1024, [&](const auto &data, const auto &sig) {
    return store::parseIndex(data, sig, candidate);
  })) return false;
  out = std::move(candidate);
  out_url = url;
  return true;
}

bool fetchDetail(const std::string &id, store::Entry &out, bool pinned = false) {
  if (id.empty() || id.size() > 31 || !std::all_of(id.begin(), id.end(), [](unsigned char ch) {
    return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_' || ch == '-';
  })) return false;
  const bool browsing = pinned && bool(status().page_catalog);
  store::Index &index = browsing ? g_browse_index : g_store_index;
  std::string &path = browsing ? g_browse_index_url : g_store_index_url;
  if ((!browsing || index.revision.empty()) && !fetchIndex(index, path)) return false;
  return storeGet(storePrefix(path, index) + "games/" + id + ".json", 16384, [&](const auto &data, const auto &sig) {
    const auto check = store::parseDetail(data, sig, index, id, out, uint8_t(hal::arch()));
    return check == store::Check::Ok && !storeAsset(path, out.url) ? store::Check::BadCatalog : check;
  });
}

void doStore(uint32_t page, uint32_t token) {
  if (hal::net::state() != hal::net::State::Connected || !waitForTime()) return storeFail("no Wi-Fi or network time");
  if (g_initial_sync == InitialSync::Catalog) g_initial_sync = InitialSync::Update;
  auto &index = page ? g_browse_index : g_store_index;
  auto &path = page ? g_browse_index_url : g_store_index_url;
  if ((!page || index.revision.empty() || (page == 1 && !status().page_catalog)) && !fetchIndex(index, path))
    return storeFail("Store index unavailable");
  auto c = std::make_shared<store::Catalog>();
  const bool ok = page
    ? (!index.pages && page == 1) || storeGet(storePrefix(path, index) + "pages/" + std::to_string(page) + ".json",
      8192, [&](const auto &data, const auto &sig) {
        return store::parsePage(data, sig, index, page, *c, uint8_t(hal::arch()));
      })
    : storeGet(storePrefix(path, index) + "system.json", 16384, [&](const auto &data, const auto &sig) {
        const auto check = store::parseSystem(data, sig, index, *c, uint8_t(hal::arch()));
        if (check == store::Check::Ok)
          for (const auto &item : c->games) if (!storeAsset(path, item.url)) return store::Check::BadCatalog;
        return check;
      });
  // Backfill older and USB installs as their verified page is viewed. No
  // extra HTTP, no saved catalog, and no filesystem work under the status lock.
  if (ok && page)
    for (const auto &entry : c->games) library::cacheIcon(entry.id, entry.icon_base64);
  edit([&](Status &s) {
    if (page && token != g_page_token) return;
    if (!ok) {
      s.store_error = page ? "Store page unavailable; refresh the list" : "Store system apps unavailable";
      s.store = s.page_catalog || s.catalog ? Store::Ready : Store::Failed;
      return;
    }
    if (page) {
      s.page_catalog = std::move(c);
      ++s.page_epoch;
      s.page = page;
      s.pages = index.pages;
    } else {
      s.catalog = std::move(c);
    }
    s.store = Store::Ready;
    s.store_error.clear();
  });
}

void jobFail(const std::string &why) {
  hal::log("[store] install failed: %s\n", why.c_str());
  edit([&](Status &s) {
    s.job = Job::Failed;
    s.job_error = why;
  });
}

struct GameDownload {
  hal::Fs &fs;
  uint32_t total, got = 0;
  FILE *file;
  Sha512 hash;
  bool write_failed = false;
  const bool report_progress;
  int shown = 0;
  GameDownload(hal::Fs &volume, FILE *stage, uint32_t size, bool report)
      : fs(volume), total(size), file(stage), report_progress(report) {
    hash.init();
  }
  ~GameDownload() {
    if (file) fclose(file);
    fs.remove(kGameStage);
  }
  void progress(int pct) {
    if (!report_progress || pct <= shown) return;
    shown = pct;
    edit([&](Status &s) { s.job_progress = pct; });
  }
  bool close() {
    const bool ok = fclose(file) == 0;
    file = nullptr;
    return ok;
  }
};
bool toGame(void *ctx, const uint8_t *d, size_t n) {
  auto *g = static_cast<GameDownload *>(ctx);
  if (n > g->total - g->got) return false;
  if (fwrite(d, 1, n, g->file) != n) {
    g->write_failed = true;
    return false;
  }
  g->hash.update(d, n);
  g->got += uint32_t(n);
  // Reserve the final fifth for the second pass:
  // verifying the package's own signature. Do not display 100% before publish.
  constexpr unsigned end = 80;
  g->progress(int(uint64_t(g->got) * end / g->total));
  return true;
}

// Only the top-level request owns the visible job. A required driver may
// fail that request, but must never publish an unrelated ID or completion.
std::string installEntry(const std::string &id, bool primary, volumes::Destination destination = volumes::Destination::DeviceDefault) {
  if (hal::net::state() != hal::net::State::Connected || !waitForTime()) return "no Wi-Fi or network time";
  const auto st = status();
  store::Entry fetched;
  const store::Entry *e = st.catalog ? st.catalog->find(id) : nullptr;
  if (!e && st.detail && st.detail->id == id) e = st.detail.get();
  if (!e && st.remote_detail && st.remote_detail->id == id) e = st.remote_detail.get();
  if (!e && fetchDetail(id, fetched)) e = &fetched;
  if (!e) return "not in the catalog";
  if (store::systemMisfit(*e, uint8_t(hal::arch()), update::parseVersion(version()))) return "incompatible";
  const bool app = e->system || e->driver;
  const std::string path = (app ? "/apps/" : "/games/") + id + ".arc";
  hal::Fs *dst = nullptr;
  const auto preflight = [&]() -> std::string {
    return store::selectPackage(*e, path, destination, dst);
  };
  if (const auto why = preflight(); !why.empty()) return why;
  hal::Fs *existing = dst->exists(path.c_str()) ? dst : nullptr;
  // A 3D game brings the 3D driver (Store > Drivers) along, the first time.
  // The driver for this console's hardware, by the kernel's rule (driver_pick.h).
  if (!e->system && !e->driver && loader::lists(e->manifest, ARC_IF_R3D)) {
    const store::Entry *driver = st.catalog ? store::pickDriver(*st.catalog, ARC_DRIVER_RENDER3D, ARC_R3D_VERSION,
                                                                caps::hardware(), uint8_t(hal::arch()),
                                                                update::parseVersion(version()))
                                            : nullptr;
    const std::string file = driver ? "/apps/" + driver->id + ".arc" : "";
    if (driver && !volumes::disk(false).exists(file.c_str()) && !volumes::disk(true).exists(file.c_str())) {
      hal::log("[store] %s draws in 3D: installing the driver %s first\n", id.c_str(), driver->id.c_str());
      const std::string error = installEntry(driver->id, false);
      if (!error.empty()) {
        if (loader::needsInterface(e->manifest, ARC_IF_R3D)) return "3D driver: " + error;
        hal::log("[store] optional 3D driver install failed: %s\n", error.c_str());
      }
    }
  }
  // Driver installation may have consumed space or the card may have been removed.
  if (const auto why = preflight(); !why.empty()) return why;
  if (existing && dst != existing) return "update storage unavailable";
  FILE *stage = dst->openStage(kGameStage);
  // A mounted card can still be write protected. The real stage open is the
  // writability check; retry on Flash only before receiving any bytes.
  if (!stage && !existing && destination == volumes::Destination::DeviceDefault && dst == &volumes::disk(true)) {
    if (const auto why = store::selectPackage(*e, path, destination, dst, true); !why.empty()) return why;
    stage = dst->openStage(kGameStage);
  }
  if (!stage) return "could not create the download file";
  auto &fs = *dst;
  GameDownload g(fs, stage, e->size, primary);
  hal::log("[store] downloading %s %s (%u B)\n", id.c_str(), e->version_text.c_str(), unsigned(e->size));
  const bool system_store = primary && netdiag::systemStore(id);
  const uint32_t download_began = system_store ? netdiag::start() : 0;
  if (system_store) netdiag::event("system_store", "download_start", 0);
  const int http_status = hal::net::httpGet(e->url.c_str(), toGame, &g);
  if (system_store) netdiag::end("system_store", "download_end", download_began, http_status);
  if (g.write_failed) return "could not write the game";
  if (http_status != 200 || g.got != g.total)
    return "download: " + std::to_string(http_status) + ", " + std::to_string(g.got) + " of " + std::to_string(g.total);
  uint8_t digest[64];
  g.hash.final(digest);
  if (memcmp(digest, e->sha512, 64)) return "the download does not match the catalog (SHA-512)";
  loader::Info info;
  if (fflush(g.file) != 0) return "could not write the game";
  const uint32_t verify_began = system_store ? netdiag::start() : 0;
  if (system_store) netdiag::event("system_store", "verify_start", 0);
  const auto verified = +[](void *ctx, size_t checked, size_t total) {
    static_cast<GameDownload *>(ctx)->progress(80 + int(uint64_t(checked) * 19 / total));
  };
  const loader::Error le = loader::verifyInstall(g.file, g.got, caps::console(), info, loader::InstallSource::Normal,
                                                 nullptr, verified, &g);
  if (system_store) netdiag::end("system_store", "verify_end", verify_began, int(le));
  if (le != loader::Error::None) return loader::errorName(le);
  if (id != info.manifest.id) return "the module is another game";
  const uint8_t kind = e->driver ? ARC_KIND_DRIVER : e->system ? ARC_KIND_SYSTEM : ARC_KIND_GAME;
  if (info.manifest.kind != kind) return "the module is not what the catalog lists";
  if (app && (!info.signer || !loader::systemTrusted(info)))
    return e->driver ? "not a trusted driver" : "not a trusted system app";
  if (!g.close() || !fs.renameFile(kGameStage, path.c_str())) return "could not publish the game";
  if (!app) library::cacheIcon(id, e->icon_base64);
  hal::log("[store] installed %s %s, signed by %s\n", id.c_str(), e->version_text.c_str(),
           info.signer ? info.signer : "unsigned");
  // A dependency is installed even if the primary package fails afterwards.
  if (!primary) edit([](Status &s) { ++s.installs; });
  return {};
}

void doInstallGame(const std::string &id, volumes::Destination destination) {
  const bool system_store = netdiag::systemStore(id);
  const uint32_t began = system_store ? netdiag::start() : 0;
  if (system_store) netdiag::event("system_store", "worker_start", 0);
  edit([&](Status &s) {
    s.job = Job::Downloading;
    s.job_id = id;
    s.job_progress = 0;
    s.job_error.clear();
  });
#if defined(ARCLET_STUDIO_S3)
  if (system_store) g_install_trace_pending.store(false, std::memory_order_relaxed);
#endif
  const std::string error = installEntry(id, true, destination);
  if (system_store) netdiag::end("system_store", "worker_end", began, error.empty() ? 0 : -1);
  if (!error.empty()) return jobFail(error);
  edit([](Status &s) {
    s.job = Job::Installed;
    s.job_progress = 100;
    s.installs++;
  });
}

#if defined(ARCLET_STUDIO_S3)
// A system-catalog refresh races the launcher's explicit Store install after
// first sync. If the already accepted, signed system catalog has a usable
// entry, install first and then run the queued refresh in this same pass.
template <class Install, class Refresh>
void runStudioStoreFront(std::string &wanted, uint32_t page, const store::Catalog *catalog,
                         bool online, uint8_t arch, uint32_t system, Install install, Refresh refresh) {
  if (page == 0 && wanted == "store" && online && catalog && !catalog->signer.empty()) {
    const auto *entry = catalog->find(wanted);
    if (entry && entry->system && !entry->driver && entry->size &&
        !store::systemMisfit(*entry, arch, system)) {
      install(wanted);
      wanted.clear();
    }
  }
  refresh();
}
#endif

// ---- the task

// Protected queue/control live under g_lock. The network task is the sole
// owner of the cached launch lease. Testers use this worker exclusively so no
// general identity/lobby, Store requests, or radio management are admitted.
constexpr char cloudScratch[] = "/.arclet-transfer.tmp";
cloud_database::Stage openCloudStage(uint32_t bytes) {
  // One queue owns this reserved file. A new transfer clears crash residue.
  for (auto *fs : {&hal::fsCard(), &hal::fsStorage()}) {
    if (!fs->mounted()) continue;
    fs->remove(cloudScratch);
    const auto space = fs->usage();
    if (space.used + bytes + 8192 > space.total) continue;
    if (FILE *f = fs->openStage(cloudScratch)) {
      auto cleanup = fs == &hal::fsCard() ? +[] { hal::fsCard().remove(cloudScratch); }
                                          : +[] { hal::fsStorage().remove(cloudScratch); };
      return cloud_database::Stage(f, {cleanup});
    }
  }
  return {};
}
cloud_database::Queue database;
cloud_database::Lease dataLease;
bool hadScopedDatabase = false;

// Single-worker scoped exchange. A profile change, expiry or HOME invalidates any
// outstanding result without handing a new game the previous run's mailbox.
namespace gs = game_service;
struct GameLane {
  cloud_database::Scope proof{};
  gs::Command command{};
  gs::Answer result{};
  IdState state=IdState::Idle;
  uint32_t epoch=0, seatGeneration=0;
  bool privateOnly=false;
  uint64_t renewAt=0, seatUntil=0;
  bool valid(uint64_t now) const { return proof.slot>=0 && proof.game[0] && (!proof.deadlineUs || now<proof.deadlineUs); }
  void revoke() { ++epoch; proof={}; command={}; result={}; state=IdState::Idle; renewAt=seatUntil=0; }
} lane;
// How long a game's request may take. The first one also opens the connection: a TLS handshake
// with Arclet Network takes about 4 s on an ESP32, and more on a weak signal.
constexpr uint64_t kGameRequestUs = 20000000;
// A game waiting for a match or its data goes before the check for a new system.
bool backgroundMustYield() {
  Locked l;
  return g_paused || lane.state == IdState::Queued || database.waiting() || storePendingLocked() || g_want_scan || g_want_join || g_want_forget ||
         g_want_check || g_want_install || idState == IdState::Queued ||
         syncState == IdState::Queued || database.scopedOnly() || lane.privateOnly;
}
bool stepGameService() {
  struct Work { cloud_database::Scope scope; gs::Command command; uint32_t epoch, seatGeneration; uint64_t until; } w;
  auto now=hal::micros64();
  {
    Locked lock;
    if(g_paused || !lane.valid(now))return false;
    if(lane.seatUntil && now>=lane.seatUntil)lane.renewAt=lane.seatUntil=0;
    if(lane.renewAt && now>=lane.renewAt) {
      w.command.action=gs::Action::Renew;
      lane.renewAt=now+2000000;
    } else if(lane.state==IdState::Queued){w.command=lane.command;lane.state=IdState::Busy;}
    else return false;
    w.scope=lane.proof;w.epoch=lane.epoch;w.seatGeneration=lane.seatGeneration;w.until=now+(w.command.action==gs::Action::Renew?5000000:kGameRequestUs);
  }
  noteInstallBlock(InstallBlock::GameService);
  auto current=+[](void *ctx) {
    auto &w=*static_cast<Work*>(ctx);auto t=hal::micros64();Locked lock;
    return !g_paused && w.epoch==lane.epoch && lane.valid(t) && t<w.until;
  };
  gs::Answer answer;
  std::string body;
  auto id=hal::kv::getStr("aid_device","");
  auto token=hal::kv::getStr(Profiles::key("aid_token",w.scope.slot).c_str(),"");
  if(gs::payload(body,w.scope,w.command,id,token)) {
    const cloud_database::Request req{cloud_database::Method::GameService,"/api/v1/id/game-services",{},body};
    std::string bytes(2048,'\0');
    auto wire=hal::net::cloudDatabaseHttp(req,bytes.data(),bytes.size(),current,&w);
    if(wire.length<=bytes.size() && wire.status==200){
      bytes.resize(wire.length);
      answer.status=gs::decode(bytes,w.command.action,answer)?200:-1;
    } else if(wire.status!=200)answer.status=wire.status;
  } else answer.status=403;
  for(auto *s:{&body,&id,&token}) { volatile char *p=s->data(); for(size_t i=0;i<s->size();++i)p[i]=0; }
  Locked lock;
  if(lane.epoch!=w.epoch)return true;
  if(!lane.valid(hal::micros64())) answer.status=403;
  const bool renew=w.command.action==gs::Action::Renew;
  if(renew && w.seatGeneration!=lane.seatGeneration)return true;
  // A refused destination is not a revocation of the previous admitted
  // room. Only renewal can revoke the current lease on that basis.
  if ((renew && (answer.status==401 || answer.status==403)) ||
      (answer.status==200 && w.command.action==gs::Action::Leave)) {
    lane.renewAt=lane.seatUntil=0;
  } else if(answer.status==200 && (renew || answer.ticket[0])) {
    lane.renewAt=now+5000000; lane.seatUntil=now+15000000;
  }
  if(!renew) {lane.result=answer;lane.state=IdState::Done;}
  return true;
}
bool stepDatabase() {
  using namespace cloud_database;
  Work work;
  bool only = false, picked = false;
  {
    Locked lock;
    if (dataLease.expiresUs && dataLease.launch != database.launch()) dataLease.clear();
    only = database.scopedOnly() || lane.privateOnly;
    if (hadScopedDatabase != only) {
      hadScopedDatabase = only;
      if (only) service.suspend();
      else service.resume(hal::millis());
    }
    picked = database.take(work);
  }
  if (only || picked) noteInstallBlock(InstallBlock::Database);
  if (!picked) return only;
  struct Context {
    const Work &work;
    uint64_t deadline;
  } ctx{work, hal::micros64() + (work.files && work.request.reserved ? 180000000 : kGameRequestUs)};
  const auto current = +[](void *opaque) {
    const auto &q = *static_cast<Context *>(opaque);
    const auto now = hal::micros64();
    Locked lock;
    return !g_paused && now < q.deadline && database.current(q.work) && database.validAt(now);
  };
  const Transport wire{+[](void *opaque, const Request &req, char *out, size_t cap) -> Response {
      return hal::net::cloudDatabaseHttp(req, out, cap, +[](void *inner) {
        const auto &q = *static_cast<Context *>(inner);
        const auto now = hal::micros64();
        Locked lock;
        return !g_paused && now < q.deadline && database.current(q.work) && database.validAt(now);
      }, opaque);
    }, current, +[](void *) -> uint64_t { return hal::micros64(); }, &ctx};
  auto device = hal::kv::getStr("aid_device", "");
  auto paired = hal::kv::getStr(Profiles::key("aid_token", work.scope.slot).c_str(),"");
  // Use the same persisted session as Arclet ID sync. The server verifies
  // its device, slot, account and current game grant on each lease request.
  // aid_link controls automatic re-pairing, not whether a current session exists.
  const auto got = transact(work, device, paired, dataLease, wire);
  for (auto *secret : {&device, &paired}) {
    volatile char *p = secret->data();
    for (size_t i=0;i<secret->size();++i) p[i]=0;
  }
  hal::log("[database] request %d: %ld, schema %lu, revision %s, %u B\n", int(work.request.method), long(got.status),
           (unsigned long)got.schema, got.revision ? "set" : "none", unsigned(got.length));
  Locked lock;
  database.finish(work,got.status,{got.revision,got.schema,uint16_t(got.length),uint16_t(got.length >> 16)});
  return true;
}

void step() {
  if (stepGameService() || stepDatabase()) return;
  bool identityJob = false, syncJob = false, paused = false, seat = false;
  {
    Locked l;
    if (g_paused) paused = true;
    else if (idState == IdState::Queued) {
      idState = IdState::Busy;
      identityJob = true;
    } else if (lane.seatUntil && hal::micros64()<lane.seatUntil) {
      // Do not start a slow catalog/package/OTA job during a short seat lease.
      // The game's scoped data worker and normal interactive Sessions controls
      // still run; opportunistic launcher work can resume after the game.
      seat = true;
    } else if (syncState == IdState::Queued && !storePendingLocked()) {
      syncState = IdState::Busy;
      syncJob = true;
    }
  }
  if (paused || seat) {
    noteInstallBlock(paused ? InstallBlock::Paused : InstallBlock::Seat);
    return;
  }
  if (syncJob) {
    noteInstallBlock(InstallBlock::Sync);
    auto sample = [](bool card) -> identity::StorageVolume {
      using State = identity::StorageVolume::State;
      auto &fs = volumes::disk(card);
      if (!fs.mounted()) {
        return {card && hal::cardState() == hal::CardState::NeedsFormat ? State::NeedsFormat : State::Unavailable, 0, 0};
      }
      const auto u = fs.usage();
      if (!u.total || u.used > u.total) return {State::Unknown, 0, 0};
      return {State::Mounted, u.total, u.total - u.used};
    };
    syncRequest.internalStorage = sample(false);
    syncRequest.sdStorage = sample(true);
    syncRequest.hasStorage = true;
    const auto policy=volumes::gamePolicy();
    syncRequest.available = policy==volumes::GamePolicy::Ask ? 0 :
                            (policy==volumes::GamePolicy::SD ? syncRequest.sdStorage : syncRequest.internalStorage).free;
    auto result = runIdentity(syncSlot, syncRequest);
    Locked l;
    syncResult = std::move(result);
    syncRequest = identity::Request(identity::Op::Sync);
    syncState = IdState::Done;
    return;
  }
  if (identityJob) {
    noteInstallBlock(InstallBlock::Identity);
    // Right after joining there is no time yet, and without it no request is sent: wait
    // instead of telling the player that the service is offline.
    if (hal::net::state() == hal::net::State::Connected) waitForTime();
    auto result = runIdentity(idSlot, idRequest);
    Locked l;
    idRequest.wipe();
    idRequest = identity::Request(identity::Op::Me);
    idResult = idAbandoned ? identity::Reply{} : std::move(result);
    idState = idAbandoned ? IdState::Idle : IdState::Done;
    idAbandoned = false;
    return;
  }
  bool want_scan, want_join, want_forget, want_check, want_install, want_store;
  auto destination = volumes::Destination::DeviceDefault;
  std::string join_ssid, join_pass, want_game, want_detail, want_remote;
  uint32_t page = 0, token = 0, detail_token = 0;
  {
    Locked l;
    if (g_paused) return;  // keep pending requests for resume()
    want_scan = g_want_scan;
    want_join = g_want_join;
    want_forget = g_want_forget;
    want_check = g_want_check;
    want_install = g_want_install;
    want_store = g_want_store;
    page = g_page_request; token = g_page_token;
    want_detail.swap(g_detail_request); detail_token = g_detail_token;
    want_remote.swap(g_remote_request);
    want_game.swap(g_want_game);
    std::swap(destination, g_game_destination);
    join_ssid.swap(g_join_ssid);
    join_pass.swap(g_join_pass);
    g_want_scan = g_want_join = g_want_forget = g_want_check = g_want_install = g_want_store = false;
  }
  if (netdiag::systemStore(want_game)) netdiag::event("system_store", "dequeued", 0);
  if (want_forget) {
    hal::kv::setStr("wifi_ssid", "");
    hal::kv::setStr("wifi_pass", "");
    radioOff();
    edit([](Status &s) {
      s.saved = false;
      s.ssid.clear();
    });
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
    // Scanning on a fresh console starts the station but does not associate it.
    // Keep that station alive; switching an existing network still resets it.
    const bool scanned = !join_ssid.empty() && g_radio && hal::net::state() == hal::net::State::Off &&
                         hal::kv::getStr("wifi_ssid", "").empty();
    hal::kv::setStr("wifi_ssid", join_ssid.c_str());
    hal::kv::setStr("wifi_pass", join_pass.c_str());
    if (!scanned) radioOff();
    if (!join_ssid.empty()) join(join_ssid, join_pass, scanned);
    join_pass.assign(join_pass.size(), '\0');
    edit([&](Status &s) { s.saved = !join_ssid.empty(); });
  }

  // join the saved network
  const std::string saved = configuredNetwork();
  if (hal::net::state() == hal::net::State::Off && !saved.empty() &&
      (!g_retry_pending || hal::millis() - g_failed_at >= kRetryMs)) {
    g_retry_pending = false;
    netdiag::event("boot", "link_start", 0);
    join(saved, hal::kv::getStr("wifi_pass", ""));
  }
  if (!g_radio) {
    if (want_store) storeFail("no Wi-Fi");
    if (!want_detail.empty()) edit([&](Status &s) { if (detail_token == g_detail_token) s.detail_loading = false; });
    if (!want_remote.empty()) edit([](Status &s) { s.remote_detail_loading = false; });
    if (!want_game.empty()) {
      if (netdiag::systemStore(want_game)) noteInstallBlock(InstallBlock::NoRadio);
      jobFail("no Wi-Fi");
#if defined(ARCLET_STUDIO_S3)
      if (netdiag::systemStore(want_game)) g_install_trace_pending.store(false, std::memory_order_relaxed);
#endif
    }
    return;
  }

  const hal::net::State ns = hal::net::poll();
  if (ns != hal::net::State::Connected) {
    edit([](Status &s) {
      if (s.wifi != Wifi::Connected) return;
      s.wifi = Wifi::Connecting;
      s.page_catalog.reset();
      s.detail.reset();
      s.page = s.pages = 0;
      ++s.page_epoch; ++g_page_token; ++g_detail_token;
      s.detail_loading = false;
    });
  }
  if (ns == hal::net::State::Connected) {
    const std::string ip = hal::net::ip();
    bool was;
    {
      Locked l;
      was = g_st.wifi == Wifi::Connected;
      g_st.ip = ip;
      g_st.wifi = Wifi::Connected;
    }
    const uint32_t now = hal::millis();
    if (!was) {
      hal::log("[net] connected to '%s', %s\n", saved.c_str(), ip.c_str());
      netdiag::end("boot", "link_ready", g_connect_started);
      service.resume(now);
    }
    const bool time_valid = hal::net::timeValid();
    if (!g_time_requested || (!time_valid && now - g_time_requested_at >= 5000)) {
      askTime();
      g_time_requested = true;
      g_time_requested_at = hal::millis();
    }
    if (time_valid && g_initial_sync == InitialSync::Catalog) {
      netdiag::end("time", "sntp_ready", g_time_requested_at);
      g_initial_sync = InitialSync::Update;
      if (!want_store) { want_store = true; page = 0; }
    }
  } else if (ns == hal::net::State::Failed ||
             (ns == hal::net::State::Connecting &&
              hal::millis() - g_connect_started >= kConnectTimeoutMs)) {
    netdiag::end("boot", "link_failed", g_connect_started, int(ns));
    hal::log("[net] could not join '%s'\n", saved.c_str());
    radioOff();
    g_retry_pending = true;
    g_failed_at = hal::millis();
    edit([&](Status &s) { s.wifi = Wifi::Failed; });
  }

  if (want_check) {
    noteInstallBlock(InstallBlock::Update);
    if (g_initial_sync == InitialSync::Update) g_initial_sync = InitialSync::Done;
    const uint32_t began = netdiag::start();
    netdiag::event("worker", "update_start", 0);
    doCheck();
    netdiag::end("worker", "update_end", began);
  }
  {
    Locked l;
    if (g_paused) {
      g_want_store |= want_store;
      if (g_detail_request.empty()) g_detail_request.swap(want_detail);
      if (g_remote_request.empty()) g_remote_request.swap(want_remote);
      g_want_install |= want_install;
      if (g_want_game.empty()) { g_want_game.swap(want_game); std::swap(destination, g_game_destination); }
      paused = true;
    }
  }
  if (paused) {
    noteInstallBlock(InstallBlock::Paused);
    return;
  }
  if (want_store) {
    const auto refresh = [&] {
      noteInstallBlock(InstallBlock::Catalog);
      const uint32_t began = netdiag::start();
      netdiag::event("worker", "store_start", 0);
      doStore(page, token);
      netdiag::end("worker", "store_end", began);
    };
#if defined(ARCLET_STUDIO_S3)
    if (page == 0 && want_game == "store" && ns == hal::net::State::Connected &&
        hal::net::timeValid()) {
      // Snapshot only the immutable, verified system catalog; do not hold
      // g_lock over either network operation.
      std::shared_ptr<const store::Catalog> catalog;
      {
        Locked l;
        catalog = g_st.catalog;
      }
      runStudioStoreFront(want_game, page, catalog.get(), true, uint8_t(hal::arch()),
                          update::parseVersion(version()), [&](const std::string &id) { doInstallGame(id, destination); }, refresh);
    } else refresh();
#else
    refresh();
#endif
  }
  if (!want_detail.empty()) {
    noteInstallBlock(InstallBlock::Detail);
    auto entry = std::make_shared<store::Entry>();
    if (hal::net::state() != hal::net::State::Connected || !waitForTime() || !fetchDetail(want_detail, *entry, true))
      entry.reset();
    edit([&](Status &s) {
      if (detail_token != g_detail_token) return;
      s.detail = entry;
      s.detail_loading = false;
    });
  }
  if (!want_remote.empty()) {
    noteInstallBlock(InstallBlock::Detail);
    auto entry = std::make_shared<store::Entry>();
    if (hal::net::state() != hal::net::State::Connected || !waitForTime() || !fetchDetail(want_remote, *entry))
      entry.reset();
    edit([&](Status &s) {
      if (!g_remote_request.empty()) return;
      s.remote_detail = std::move(entry);
      s.remote_detail_loading = false;
    });
  }
  if (!want_game.empty()) doInstallGame(want_game, destination);
  if (want_install) doInstall();
  if (want_install || want_check || want_store || !want_game.empty() || !want_detail.empty() || !want_remote.empty() ||
      ns != hal::net::State::Connected || !hal::net::timeValid()) return;
  bool auto_check;
  {
    // A Store request may have arrived while this iteration handled Wi-Fi.
    Locked l;
    if (g_paused || storePendingLocked() || g_want_check || g_want_install) return;
    auto_check = g_initial_sync == InitialSync::Update;
    if (auto_check) g_initial_sync = InitialSync::Done;
  }
  if (auto_check) {
    noteInstallBlock(InstallBlock::Update);
    const uint32_t began = netdiag::start();
    netdiag::event("worker", "update_start", 0);
    doCheck(true);
    netdiag::end("worker", "update_end", began);
  } else service.poll(hal::millis(), backgroundMustYield);
}

void task(void *) {
  // Created below the system loop so that the radio waits until the boot has finished.
  hal::taskSetSelfPriority(hal::kPrioNetwork);
  for (;;) {
#if defined(ARCLET_STUDIO_S3)
    const bool pending = g_install_trace_pending.load(std::memory_order_acquire);
    if (!pending) {
      g_install_trace_wait_sent = false;
      g_install_trace_heartbeat.clear();
      g_install_trace_block.clear();
    } else if (!g_install_trace_wait_sent) {
      g_install_trace_wait_sent = true;
      netdiag::end("system_store", "worker_wait", g_install_trace_since.load(std::memory_order_relaxed));
    }
#endif
    hal::semTake(g_step_lock, hal::kForever);
#if defined(ARCLET_STUDIO_S3)
    if (g_install_trace_pending.load(std::memory_order_acquire) &&
        g_install_trace_heartbeat.sample(netdiag::start(), 0, 5000))
      netdiag::end("system_store", "heartbeat", g_install_trace_since.load(std::memory_order_relaxed));
#endif
    step();
    hal::semGive(g_step_lock);
    hal::delayMs(100);
  }
}
}  // namespace

void downloadPackage(const std::string &url, const std::string &body, identity::Reply &out,
                  const std::vector<uint8_t> &icon) {
  if (out.operation != "test" &&
      (out.operation != "import" || !imported::validId(out.importRuntime, out.game))) {
    out.status = 422;
    return;
  }
  if (out.operation == "import" && out.destination != volumes::Destination::DeviceDefault) {
    hal::Fs *dst = nullptr;
    if (const auto why = volumes::selectInstall(volumes::Games, imported::packagePath(out.importRuntime,out.game), out.destination, dst)) {
      out.status = 409; out.code = why; return;
    }
    // This ceiling is on private transfer bytes, not a promise that a given
    // runtime can launch a 128 MiB package. Keep Java's tighter contract.
    if (!out.packageBytes || out.packageBytes > 128u*1024*1024 ||
        (out.importRuntime == imported::Runtime::JavaMe && out.packageBytes > (4u<<20)+4096)) {
      out.status=422; out.code="package size unsupported"; return;
    }
    if (auto why = volumes::capacity(*dst, out.packageBytes); !why.empty()) {
      out.status=507; out.code=why; return;
    }
  }
  struct Download { identity::Reply &reply; const std::vector<uint8_t> &icon; } download{out, icon};
  out.status = hal::net::postStream(url.c_str(), body, [](void *ctx, uint32_t size, hal::net::Reader read, void *stream) {
    auto &job = *static_cast<Download *>(ctx);
    auto &reply = job.reply;
    if (!size || (reply.packageBytes && size != reply.packageBytes)) return 422;
    struct Transfer {
      hal::net::Reader read;
      void *stream;
      uint32_t size, received = 0;
      int percent = 0;
      bool interrupted = false;
    } transfer{read, stream, size};
    edit([](Status &s) { s.package_progress = 0; });
    const auto receive = [](void *ctx, uint8_t *data, size_t len) {
      auto &t = *static_cast<Transfer *>(ctx);
      if (!t.read(t.stream, data, len)) {
        t.interrupted = true;
        return false;
      }
      t.received += len;
      const int percent = int(uint64_t(t.received) * 100 / t.size);
      if (percent != t.percent) {
        t.percent = percent;
        edit([&](Status &s) { s.package_progress = percent; });
      }
      return true;
    };
    if (reply.operation=="test") {
      auto &flash=hal::fsStorage();
      if (uint64_t(flash.usedBytes())+size+8192>flash.totalBytes()) return 507;
      if (flash.writeStreamAtomic("/.test.arc", size, receive, &transfer)) return 200;
      return transfer.interrupted ? 0 : 507;
    }
    const auto title = [](const char *name) {
      edit([&](Status &s) { s.package_title = name; });
    };
    using imported::Install;
    const auto installed = imported::install(reply.importRuntime, size, receive, &transfer,
                                              {reply.game.c_str(), title, &job.icon, 8192, reply.destination});
    if (installed.status == Install::NoRoom)
      reply.code = "need:" + std::to_string(installed.missing);
    switch (installed.status) {
      case Install::Ok: return 200;
      case Install::Interrupted: return 0;
      case Install::Invalid: return 422;
      default: return 507;
    }
  }, &download);
}

bool submitSync(int slot, identity::Request request) {
  Locked l;
  if (g_paused || syncState != IdState::Idle) return false;
  if (request.op == identity::Op::Package) {
    g_st.package_title.clear();
    g_st.package_progress = -1;
  }
  syncSlot = slot;
  syncRequest = std::move(request);
  syncState = IdState::Queued;
  return true;
}
bool takeSync(identity::Reply &reply) {
  Locked l;
  if (syncState != IdState::Done) return false;
  reply = std::move(syncResult);
  syncState = IdState::Idle;
  return true;
}

bool submitIdentity(int slot, const identity::Request &request) {
  Locked l;
  if (g_paused || idState != IdState::Idle) return false;
  idSlot = slot;
  idRequest = request;
  idState = IdState::Queued;
  return true;
}
bool takeIdentity(identity::Reply &reply) {
  Locked l;
  if (idState != IdState::Done) return false;
  reply = std::move(idResult);
  idState = IdState::Idle;
  return true;
}

void abandonIdentity() {
  Locked l;
  if (idState == IdState::Busy) {
    idAbandoned = true;
    return;
  }
  idRequest.wipe();
  idRequest = identity::Request(identity::Op::Me);
  idResult = {};
  idState = IdState::Idle;
}

bool serviceAvailable() { return service.ready(); }

const char *version() { return ARCLET_VERSION; }

std::string storeUrl() {
  const std::string url = hal::kv::getStr("store_url", kDefaultStoreUrl);
  return url.empty() ? kDefaultStoreUrl : url;
}
void setStoreUrl(const std::string &url) {
  if (g_step_lock) hal::semTake(g_step_lock, hal::kForever);
  hal::kv::setStr("store_url", url.empty() ? kDefaultStoreUrl : url.c_str());
  invalidateStoreSnapshot();
  if (g_step_lock) hal::semGive(g_step_lock);
}
void storeRefresh() {
  netdiag::event("worker", "store_queued", 0);
  Locked l;
  g_page_request = 0;
  g_want_store = true;
  g_st.store = Store::Loading;
}
void storePage(uint32_t page) {
  if (page) netdiag::event("worker", "store_queued", 0);
  Locked l;
  ++g_page_token;
  g_page_request = page;
  if (!page) {
    g_want_store = false;
    ++g_detail_token;
    g_detail_request.clear();
    g_st.detail_loading = false;
    g_st.page_catalog.reset(); g_st.detail.reset();
    g_st.page = g_st.pages = 0;
    ++g_st.page_epoch;
    g_st.store = g_st.catalog ? Store::Ready : Store::Empty;
    return;
  }
  g_want_store = true;
  g_st.store = Store::Loading;
}
void storeDetail(const std::string &id) {
  Locked l;
  ++g_detail_token;
  g_detail_request = id;
  g_st.detail.reset();
  g_st.detail_loading = !id.empty();
}
void storeRemoteDetail(const std::string &id) {
  Locked l;
  g_remote_request = id;
  g_st.remote_detail.reset();
  g_st.remote_detail_loading = !id.empty();
}
void storeInstall(const std::string &id, volumes::Destination destination) {
  const bool system_store = netdiag::systemStore(id);
  const uint32_t began = system_store ? netdiag::start() : 0;
  {
    Locked l;
    g_want_game = id;
    g_game_destination = destination;
    g_st.job = Job::Downloading;
    g_st.job_id = id;
    g_st.job_progress = 0;
#if defined(ARCLET_STUDIO_S3)
    g_install_trace_since.store(began, std::memory_order_relaxed);
    g_install_trace_pending.store(system_store, std::memory_order_release);
#endif
  }
  if (system_store) netdiag::end("system_store", "accepted", began);
}

std::string updateUrl() {
  const std::string url = hal::kv::getStr("upd_url", "");
#if defined(ARCLET_STUDIO_S3)
  // Migrate built-in defaults from old virtual images without changing genuine
  // custom endpoints or saved data.
  if (url == kPreviousStudioUrl || url == kPhysicalDefaultUrl) return kDefaultUrl;
#endif
  return validUpdateUrl(url) ? url : kDefaultUrl;
}

bool setUpdateUrl(const std::string &url) {
  if (!url.empty() && !validUpdateUrl(url)) return false;
  hal::kv::setStr("upd_url", url.empty() ? kDefaultUrl : url.c_str());
  return true;
}

bool begin() {
  // Reclaim the two format-0 files left by firmware that kept the catalog offline.
  hal::fsStorage().remove("/store/catalog.json");
  hal::fsStorage().remove("/store/catalog.sig");
  hal::fsStorage().remove("/.test.arc");
  for (bool sd : {false, true}) volumes::disk(sd).remove(kGameStage);  // reclaim an interrupted download after power loss
  g_lock = hal::mutexNew();
  // Not a mutex: it is held for a whole step, and FreeRTOS gives a task its own priority back
  // only when the task holds no mutex at all. TCP/IP waiting a moment for another lock left
  // the network at TCP/IP's priority to the end of a handshake: no display, no buttons.
  g_step_lock = hal::semBinary(true);
  g_st.ssid = configuredNetwork();
  g_st.saved = !g_st.ssid.empty();
  const bool ready = g_lock && g_step_lock && hal::taskSpawn("network", task, nullptr, 12 * 1024, 1, hal::kCoreSystem);
  netdiag::event("boot", "network_ready", 0, ready ? 0 : -1);
  return ready;
}

Status status() {
  Locked l;
  return g_st;
}

Wifi wifiState() {
  Locked l;
  return g_st.wifi;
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
  // An in-flight HTTPS request can hold TLS buffers well after a one-second
  // delay. Wait for its cleanup before sizing the game's heap.
  if (!g_step_lock) return;
  hal::semTake(g_step_lock, hal::kForever);
  radioOff(true);
  hal::semGive(g_step_lock);
}
bool tryPause() {
  {
    Locked l;
    g_paused = true;
  }
  if (!g_step_lock) return true;
  if (!hal::semTake(g_step_lock, 0)) return false;
  radioOff(true);
  hal::semGive(g_step_lock);
  return true;
}
void resume() {
  Locked l;
  g_paused = false;
}
bool startGameServices(const cloud_database::Scope &s) {
  if(!g_lock || !g_step_lock || s.slot<0 || !s.game[0] || s.slot>=Profiles::limit || (s.job && (s.deadlineUs<=hal::micros64() || s.developer)))return false;
  {Locked lock; if(g_paused || lane.proof.slot>=0)return false;
   lane.revoke(); lane.proof=s;lane.privateOnly=bool(s.job);}
  if(s.job){hal::semTake(g_step_lock,hal::kForever);hal::semGive(g_step_lock);}
  return true;
}
void revokeGameServices() {if(g_lock){Locked lock; lane.revoke();}}
void stopGameServices() {if(g_lock){Locked lock;lane.revoke();lane.privateOnly=false;}}
bool gameSeatValid() {
  Locked lock;auto t=hal::micros64();
  return !g_paused && lane.valid(t) && t<lane.seatUntil;
}
void endGameSeat() {Locked lock;++lane.seatGeneration;lane.renewAt=lane.seatUntil=0;}
bool submitGameService(int slot,const gs::Command &q) {
  Locked lock;
  if(g_paused || !lane.valid(hal::micros64()) || slot!=lane.proof.slot || lane.state!=IdState::Idle ||
      q.action==gs::Action::Renew || !gs::valid(q))return false;
  lane.command=q;lane.state=IdState::Queued;return true;
}
bool takeGameService(gs::Answer &answer) {
  Locked lock;
  if(g_paused || !lane.valid(hal::micros64())) {answer={};answer.status=403;return true;}
  if(lane.state!=IdState::Done)return false;
  answer=lane.result;lane.result={};lane.command={};lane.state=IdState::Idle;return true;
}
bool startDatabase(const cloud_database::Scope &scope) {
  if (!g_lock || !g_step_lock || !scope.active() || scope.slot >= Profiles::limit)
    return false;
  auto device = hal::kv::getStr("aid_device", "");
  auto paired = hal::kv::getStr(Profiles::key("aid_token",scope.slot).c_str(),"");
  const bool session = cloud_database::hex(device, 64) && cloud_database::hex(paired, 64);
  for (auto *secret : {&device, &paired}) {
    volatile char *p = secret->data();
    for (size_t i=0;i<secret->size();++i) p[i]=0;
  }
  if (!session) return false;
  // Wait only on the supervisor during launch, not on any render-thread call.
  // Stop admitting normal background jobs before a scoped Testers game runs.
  {
    Locked lock;
    if (g_paused || database.active()) return false;
    database.start(scope, openCloudStage);
  }
  if (scope.job) {
    hal::semTake(g_step_lock, hal::kForever);
    hal::semGive(g_step_lock);
  }
  return true;
}

cloud_database::Stage cloudStage(uint32_t bytes) { return openCloudStage(bytes); }

int32_t verifyStudioDatabase() {
  // Wi-Fi may still be joining after the serial reset. The network task owns
  // all TLS and credentials. Only the launcher waits for the lease.
  const uint32_t started = hal::millis();
  while (hal::net::state() != hal::net::State::Connected || !hal::net::timeValid()) {
    if (hal::millis() - started >= 15000) return ARC_DATABASE_OFFLINE;
    hal::delayMs(50);
  }
  {
    Locked lock;
    if (g_paused || !database.preflight()) return ARC_DATABASE_UNAVAILABLE;
  }
  ArcLocal reply{};
  while (hal::millis() - started < 25000) {
    {
      Locked lock;
      if (g_paused || !database.validAt(hal::micros64())) return ARC_DATABASE_UNAVAILABLE;
      const auto code = database.call(database.available(true) ? ARC_OP_FILES_POLL : ARC_OP_DATABASE_POLL, 0, reply, true);
      if (code) return code;
    }
    hal::delayMs(20);
  }
  return ARC_DATABASE_OFFLINE;
}

void stopDatabase() {
  if (!g_lock) return;
  Locked lock;
  database.stop();
}

bool databaseAvailable(bool files) {
  if (!g_lock) return false;
  Locked lock;
  return !g_paused && database.validAt(hal::micros64()) && database.available(files);
}

int32_t databaseCall(int32_t op, uint32_t arg, ArcLocal *message) {
  if (!g_lock || !message) return ARC_DATABASE_UNAVAILABLE;
  const bool online = hal::net::state() == hal::net::State::Connected && hal::net::timeValid();
  Locked lock;
  if (g_paused || !database.validAt(hal::micros64())) return ARC_DATABASE_UNAVAILABLE;
  const auto result = database.call(op,arg,*message,online);
  if (database.tracing() && hal::consoleEnabled()) {
    const bool files = op >= ARC_OP_FILES_BEGIN && op <= ARC_OP_FILES_CANCEL;
    if (files) op = ARC_OP_DATABASE_BEGIN + (op - ARC_OP_FILES_BEGIN);
    const char *tag = files ? "files" : "db";
    if (op == ARC_OP_DATABASE_BEGIN && message->size == sizeof(ArcDatabaseRequest)) {
      ArcDatabaseRequest req{};
      memcpy(&req, message->data, sizeof req);
      hal::log("[studio-%s] begin %u %u\n", tag, unsigned(req.method), unsigned(cloud_database::payloadSize(req)));
    }
    if (op == ARC_OP_DATABASE_CANCEL || result < 0 || (op == ARC_OP_DATABASE_POLL && result)) {
      ArcDatabaseResult reply{};
      if (op == ARC_OP_DATABASE_POLL && result == 200 && message->size == sizeof reply)
        memcpy(&reply, message->data, sizeof reply);
      hal::log("[studio-%s] end %ld %u\n", tag, long(op == ARC_OP_DATABASE_CANCEL ? ARC_DATABASE_CANCELLED : result), unsigned(cloud_database::receivedSize(reply)));
    }
  }
  return result;
}

void checkUpdate() {
  netdiag::event("worker", "update_queued", 0);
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

}  // namespace arclet::network
