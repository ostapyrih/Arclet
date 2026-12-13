#include "kernel/volumes.h"
// Package storage and launch bridge for the separately installed Java ME runtime.
#include "kernel/j2me.h"

#include <stdio.h>
#include <string.h>
#include <setjmp.h>
#include <arclet/java_host.h>

#include <algorithm>
#include <atomic>
#include <deque>
#include <memory>
#include <new>

#include "apps/j2me/cache.h"
#include "apps/j2me/midp/midp.h"
#include "apps/j2me/vm/inflate.h"
#include "kernel/loader/flash_module.h"
#include "kernel/sysapp.h"
#include "boards/board.h"
#include "hal/devices.h"
#include "engine/gfx.h"
#include "hal/hal.h"
#include "hal/ota.h"
#include "hal/storage.h"
#include "kernel/caps.h"
#include "kernel/diagnostics.h"
#include "kernel/runner.h"
#include "kernel/saves.h"
#include "kernel/settings.h"

#ifndef ARCLET_BOARD_ID
#define ARCLET_BOARD_ID "unknown"
#endif

namespace arclet::j2me_host {

using namespace arclet::j2me;

namespace {

constexpr char kStage[] = "/j2me-upload.tmp";
std::atomic<bool> g_installing{false};
static_assert(hal::kFileStreamChunk >= sizeof(PackageHeader));

bool validGame(const CacheHeader &h) {
  const uint32_t slot = hal::ota::slotSize();
  return h.magic == kCacheMagic && h.version == kCacheVersion && slot >= kCacheImageOffset &&
         h.image_size >= sizeof(ImageHeader) && h.image_size <= slot - kCacheImageOffset &&
         h.name[sizeof h.name - 1] == 0 && h.vendor[sizeof h.vendor - 1] == 0;
}

bool validPackage(const PackageHeader &h) {
  if (!validGame(h.game) || h.magic != kPackageMagic || h.version != kPackageVersion) return false;
  const uint32_t blocks = (h.game.image_size - 1) / kPackageBlock + 1;
  const uint32_t overhead = sizeof(h) + 4 * blocks;
  return h.size > overhead && h.size <= overhead + h.game.image_size;
}

bool readPackage(hal::Fs &fs, const char *path, PackageHeader &h) {
  return fs.readAt(path, 0, &h, sizeof h) == sizeof h && validPackage(h);
}

bool readLegacy(CacheHeader &h) {
  return hal::ota::spareRead(0, &h, sizeof h) && validGame(h);
}

bool confirmLegacyAdoption() {
  // NOR flash can change 1 bits to 0 without erasing. This prevents a
  // deleted persistent installation from reappearing as a legacy game.
  const uint32_t migrated = 0;
  return hal::ota::spareWrite(offsetof(CacheHeader, version), &migrated, sizeof migrated);
}

std::string oldId(const CacheHeader &h) {
  char id[16];
  snprintf(id, sizeof id, "java-%08x", unsigned(h.jar_crc ? h.jar_crc : h.image_crc));
  return id;
}

std::string gameId(const CacheHeader &h) {
  if (h.has_suite_id != 1) return oldId(h);
  std::string id = "java-";
  constexpr char hex[] = "0123456789abcdef";
  for (uint8_t byte : h.suite_id) {
    id += hex[byte >> 4];
    id += hex[byte & 15];
  }
  return id;
}

std::string packagePath(const CacheHeader &h) { return "/games/" + gameId(h) + ".j2p"; }

bool validImage(const uint8_t *data, const PackageHeader &pkg) {
  ImageHeader image;
  memcpy(&image, data, sizeof image);
  return image.magic == kImageMagic && image.version == pkg.image_version &&
         image.size == pkg.game.image_size;
}

// The games file is authoritative. A failed validation or write leaves the slot
// with no cache header, so the interrupted restore can be retried at next launch.
bool expandPackage(hal::Fs &fs, const char *path, const PackageHeader &pkg, bool cache) {
  std::unique_ptr<uint8_t[]> buf(new (std::nothrow) uint8_t[2 * kPackageBlock]);
  if (!buf) return false;
  uint8_t *const plain = buf.get() + kPackageBlock;
  uint32_t offset = sizeof pkg, crc = 0;
  for (uint32_t pos = 0; pos < pkg.game.image_size;) {
    uint32_t len;
    if (pkg.size - offset < sizeof len ||
        fs.readAt(path, offset, &len, sizeof len) != sizeof len) return false;
    offset += sizeof len;
    const uint32_t raw = std::min(kPackageBlock, pkg.game.image_size - pos);
    if (!len || len > raw || len > pkg.size - offset) return false;
    uint8_t *dest = len == raw ? plain : buf.get();
    if (fs.readAt(path, offset, dest, len) != int32_t(len) ||
        (len < raw && !inflate(dest, len, plain, raw))) return false;
    if (!pos && !validImage(plain, pkg)) return false;
    crc = crc32(plain, raw, crc);
    if (cache && !hal::ota::spareWrite(kCacheImageOffset + pos, plain, raw)) return false;
    offset += len;
    pos += raw;
    hal::delayMs(1);
  }
  return offset == pkg.size && crc == pkg.game.image_crc;
}

struct CacheLease {
  const bool held = hal::ota::spareAcquire();
  ~CacheLease() { if (held) hal::ota::spareRelease(); }
};

// ---- the game task's state (one game at a time)
const SystemApi *g_api = nullptr;
std::deque<int> g_events;
uint32_t g_last_buttons = 0;
uint32_t g_frames = 0;
std::vector<uint8_t> g_mono;      // 1024-byte frame for mono displays
std::vector<uint16_t> g_palette;  // RGB332 -> RGB565 for colour displays
std::vector<uint8_t> g_levels;
const uint8_t *g_image = nullptr;
size_t g_image_size = 0;
GameMainFn g_runtime = nullptr;
jmp_buf g_failed;

struct alignas(8) Allocation { Allocation *prev, *next; };
Allocation *g_allocations = nullptr;
void *allocate(size_t n) {
  if (n > SIZE_MAX - sizeof(Allocation)) return nullptr;
  hal::TaskSwitchGuard guard;
  const size_t bytes = n + sizeof(Allocation);
  auto *p = static_cast<Allocation *>(n >= 2048 ? hal::allocExternal(bytes) : nullptr);
  if (!p) p = static_cast<Allocation *>(hal::allocData(bytes));
  if (!p) return nullptr;
  p->prev = nullptr;
  p->next = g_allocations;
  if (p->next) p->next->prev = p;
  g_allocations = p;
  return p + 1;
}
void release(void *ptr) {
  if (!ptr) return;
  hal::TaskSwitchGuard guard;
  auto *p = static_cast<Allocation *>(ptr) - 1;
  if (p->next) p->next->prev = p->prev;
  if (p->prev) p->prev->next = p->next;
  else g_allocations = p->next;
  hal::freeMem(p);
}
void *resize(void *ptr, size_t n) {
  if (!ptr) return allocate(n);
  if (!n) { release(ptr); return nullptr; }
  if (n > SIZE_MAX - sizeof(Allocation)) return nullptr;
  hal::TaskSwitchGuard guard;
  auto *p = static_cast<Allocation *>(realloc(static_cast<Allocation *>(ptr) - 1, n + sizeof(Allocation)));
  if (!p) return nullptr;
  if (p->next) p->next->prev = p;
  if (p->prev) p->prev->next = p;
  else g_allocations = p;
  return p + 1;
}

void poll() {
  g_api->input_update();
  const uint32_t b = g_api->buttons_held();
  const uint32_t changed = b ^ g_last_buttons;
  for (int i = 0; i < 16; i++)
    if (changed & (1u << i)) g_events.push_back(((b >> i) & 1 ? 1 : 2) << 16 | i);
  g_last_buttons = b;
}

int gameMain(const SystemApi *api) {
  g_api = api;
  g_events.clear();
  g_last_buttons = 0;
  g_frames = 0;
  const ArcCaps &caps = *api->caps();
  const bool color = caps.display_class == ARC_DISPLAY_COLOR;
  ArcJavaHost h{};
  h.size = sizeof(h);
  h.image = g_image;
  h.image_size = g_image_size;
  h.allocate = allocate;
  h.resize = resize;
  h.release = release;
  h.memory = [](uint32_t *available, uint32_t *largest) {
    const auto m = hal::memInfo();
    const bool external = m.psram_free > 0;
    *available = external ? m.psram_free : m.data_free;
    const uint32_t block = external ? hal::largestExternal() : m.data_largest;
    *largest = block > 16 ? block - 16 : 0;
  };
  h.next_event = [] {
    poll();
    if (g_events.empty()) return 0;
    const int e = g_events.front();
    g_events.pop_front();
    return e;
  };
  h.buttons = [] {
    poll();
    return g_last_buttons;
  };
  if (color) {
    g_palette.resize(256);
    g_levels.resize(256);
    for (int i = 0; i < 256; i++) {
      const uint32_t c = rgb332ToRgb(uint8_t(i));
      g_palette[size_t(i)] = uint16_t(((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x1F));
      g_levels[size_t(i)] = rgb332Level(uint8_t(i));
    }
    h.present = [](const uint8_t *px, int w, int h) {
      engine::FrameRef f;
      f.pixels = px;
      f.w = w;
      f.h = h;
      f.bpp = 8;
      f.fit_to_panel = true;
      f.palette = g_palette.data();
      f.mono_levels = g_levels.data();
      if (board().display) board().display->presentFrame(f);
      g_frames++;
    };
  } else {
    g_mono.assign(1024, 0);
    h.present = [](const uint8_t *px, int w, int h) {
      rgb332ToMono(px, w, h, g_mono.data());
      g_api->present_mono(g_mono.data());
      g_frames++;
    };
  }
#if ARCLET_DEV_MODE
  h.profile_session = diagnostics::profileSession;
#endif
  h.log = hal::log;
  h.parse_double = strtod;
  h.fail = [] { longjmp(g_failed, 1); };
  h.fail_memory = [] { longjmp(g_failed, 2); };
  sysapp::setJavaHost(&h);
  switch (setjmp(g_failed)) {
    case 0: return g_runtime(api);
    case 2: return ARC_JAVA_NO_MEMORY;
    default: return -1;
  }
}

}  // namespace

static void describe(const CacheHeader &h, library::Game &out) {
  out = library::Game();
  out.java = true;
  ArcManifest &mf = out.manifest;
  mf.kind = ARC_KIND_GAME;
  mf.display_modes = ARC_MODE_MONO | ARC_MODE_COLOR;
  const std::string old = oldId(h), id = gameId(h);
  out.id = id;
  if (id != old) {
    if (!saves::migrateGame(old, id)) out.id = old;
    if (out.id == id && settings::get().last_game == old) {
      settings::get().last_game = id;
      settings::save();
    }
  }
  snprintf(mf.id, sizeof mf.id, "%s", out.id.c_str());
  strncpy(mf.title_en, h.name[0] ? h.name : "Java game", sizeof mf.title_en - 1);
  strncpy(mf.author, h.vendor, sizeof mf.author - 1);
  out.size = h.image_size;
}

void scan(std::vector<library::Game> &out) {
  for (bool card : {false, true}) {
    auto &fs = volumes::disk(card);
    for (const auto &entry : fs.list("/games")) {
      if (entry.name.size() < 5 || entry.name.compare(entry.name.size() - 4, 4, ".j2p") != 0) continue;
      const std::string path = "/games/" + entry.name;
      PackageHeader pkg;
      if (!readPackage(fs, path.c_str(), pkg) || entry.size != pkg.size || path != packagePath(pkg.game)) continue;
      library::Game game;
      describe(pkg.game, game);
      if (card && hal::fsStorage().exists(path.c_str())) continue;
      game.card = card;
      game.path = path;
      game.size = pkg.size;
      game.incompatible = pkg.image_version != kImageVersion;
      out.push_back(std::move(game));
    }
  }

  CacheHeader h;
  if (!readLegacy(h)) return;
  const std::string path = packagePath(h);
  if (std::any_of(out.begin(), out.end(), [&](const auto &g) { return g.java && g.path == path; })) return;
  library::Game game;
  describe(h, game);
  out.push_back(std::move(game));
}

void adoptLegacy() {
  // A reset during receipt or validation may leave either staging file.
  for (bool card : {false, true}) {
    auto &fs = volumes::disk(card);
    fs.remove(kStage);
    fs.remove((std::string(kStage) + ".tmp").c_str());
  }
  CacheHeader h;
  if (!readLegacy(h)) return;
  const std::string path = packagePath(h);
  CacheLease lease;
  if (!lease.held) return;
  PackageHeader existing;
  auto &fs = volumes::target(volumes::Games, path);
  if (readPackage(fs, path.c_str(), existing)) {
    confirmLegacyAdoption();
    return;
  }
  const uint8_t *img = hal::ota::spareMap(kCacheImageOffset, h.image_size);
  if (!img || crc32(img, h.image_size) != h.image_crc) return;

  // A legacy game has no compressed copy. Preserve it with raw blocks, provided
  // the volume can hold it; a later USB install can replace it with smaller blocks.
  struct Copy {
    PackageHeader pkg;
    const uint8_t *image;
    uint32_t pos = 0, block_left = 0, header_pos = 0, length_pos = 0, block_len = 0;
  } copy{{kPackageMagic, kPackageVersion, 0, kImageVersion, h}, img};
  const uint32_t blocks = (h.image_size - 1) / kPackageBlock + 1;
  copy.pkg.size = sizeof(PackageHeader) + 4 * blocks + h.image_size;
  if (!validImage(img, copy.pkg)) return;
  const bool ok = fs.writeStreamAtomic(path.c_str(), copy.pkg.size, [](void *ctx, uint8_t *out, size_t n) {
    auto &c = *static_cast<Copy *>(ctx);
    while (n) {
      if (c.header_pos < sizeof c.pkg) {
        const size_t take = std::min<size_t>(n, sizeof c.pkg - c.header_pos);
        memcpy(out, reinterpret_cast<const uint8_t *>(&c.pkg) + c.header_pos, take);
        c.header_pos += take;
        out += take;
        n -= take;
        continue;
      }
      if (!c.block_left) {
        c.block_len = std::min(kPackageBlock, c.pkg.game.image_size - c.pos);
        c.block_left = c.block_len;
        c.length_pos = 0;
      }
      if (c.length_pos < 4) {
        const size_t take = std::min(n, size_t(4 - c.length_pos));
        memcpy(out, reinterpret_cast<const uint8_t *>(&c.block_len) + c.length_pos, take);
        c.length_pos += take;
        out += take;
        n -= take;
        continue;
      }
      const size_t take = std::min(n, size_t(c.block_left));
      memcpy(out, c.image + c.pos, take);
      c.pos += take;
      c.block_left -= take;
      out += take;
      n -= take;
    }
    return true;
  }, &copy);
  if (ok) confirmLegacyAdoption();
  hal::log("[java] legacy install %s: %s\n", h.name, ok ? "saved to games" : "not enough space or write failed");
}

Install installPackage(uint32_t size, hal::Fs::Source read, void *ctx, const char *expected) {
  if (g_installing.exchange(true)) return Install::WriteFailed;
  struct Release { ~Release() { g_installing = false; } } release;
  if (size <= sizeof(PackageHeader)) return Install::Invalid;
  PackageHeader pkg;
  if (!read(ctx, reinterpret_cast<uint8_t *>(&pkg), sizeof pkg)) return Install::Interrupted;
  if (!validPackage(pkg) || pkg.size != size || pkg.image_version != kImageVersion) return Install::Invalid;
  if (expected && gameId(pkg.game) != expected) return Install::Invalid;
  auto &fs = volumes::target(volumes::Games, packagePath(pkg.game));
  if (!fs.mounted()) return Install::WriteFailed;
  fs.remove(kStage);  // an interrupted validation may have left an unpublished file
  const auto total = fs.totalBytes();
  if (size > total - std::min(total, fs.usedBytes())) return Install::NoRoom;
  struct Receive {
    const PackageHeader &header;
    hal::Fs::Source read;
    void *ctx;
    bool first = true, interrupted = false;
  } transfer{pkg, read, ctx};
  const bool received = fs.writeStreamAtomic(kStage, pkg.size, [](void *ctx, uint8_t *data, size_t len) {
    auto &rx = *static_cast<Receive *>(ctx);
    if (rx.first) {
      rx.first = false;
      memcpy(data, &rx.header, sizeof rx.header);
      data += sizeof rx.header;
      len -= sizeof rx.header;
    }
    rx.interrupted = len && !rx.read(rx.ctx, data, len);
    return !rx.interrupted;
  }, &transfer);
  Install result = transfer.interrupted ? Install::Interrupted : Install::WriteFailed;
  if (received) {
    if (!expandPackage(fs, kStage, pkg, false)) result = Install::Invalid;
    else if (fs.renameFile(kStage, packagePath(pkg.game).c_str())) result = Install::Ok;
  }
  fs.remove(kStage);
  if (result == Install::Ok) {
    CacheHeader legacy;
    if (readLegacy(legacy) && gameId(legacy) == gameId(pkg.game)) {
      CacheLease lease;
      if (lease.held) confirmLegacyAdoption();
    }
  }
  return result;
}

bool installUsb() {
  hal::log("[j2me-usb] ready %s %u\n", ARCLET_BOARD_ID, unsigned(hal::kFileStreamChunk));
  PackageHeader pkg;
  if (!hal::consoleReadExact(reinterpret_cast<uint8_t *>(&pkg), sizeof pkg)) return false;
  struct Usb { const PackageHeader &pkg; uint32_t pos = 0; } usb{pkg};
  return installPackage(pkg.size, [](void *ctx, uint8_t *data, size_t len) {
    auto &s = *static_cast<Usb *>(ctx);
    if (!s.pos) memcpy(data, &s.pkg, len);
    else {
      hal::log("[j2me-usb] send %u\n", unsigned(s.pos));
      if (!hal::consoleReadExact(data, len)) {
        hal::log("[java] USB receive interrupted at %u, expected %u bytes\n", unsigned(s.pos), unsigned(len));
        return false;
      }
    }
    s.pos += len;
    return true;
  }, &usb) == Install::Ok;
}

int run(const library::Game &g) {
  CacheLease lease;
  if (!lease.held) return -1;
  CacheHeader h;
  const uint8_t *img = nullptr;
  const bool had_cache = hal::ota::spareRead(0, &h, sizeof h);
  PackageHeader pkg;
  if (g.path.empty()) {
    if (!had_cache || !validGame(h)) return -1;
  } else {
    if (!readPackage(volumes::disk(g.card), g.path.c_str(), pkg) || pkg.image_version != kImageVersion) return -1;
    CacheHeader desired = pkg.game;
    desired.version = kInstalledCacheVersion;
    const bool same = had_cache && memcmp(&h, &desired, sizeof h) == 0;
    h = desired;
    img = same ? hal::ota::spareMap(kCacheImageOffset, h.image_size) : nullptr;
    if (!img || crc32(img, h.image_size) != h.image_crc) {
      img = nullptr;
      hal::ota::spareUnmap();
      hal::log("[java] restoring %s from games\n", g.id.c_str());
      if (!hal::ota::spareErase(kCacheImageOffset + h.image_size) || !expandPackage(volumes::disk(g.card), g.path.c_str(), pkg, true) ||
          !hal::ota::spareWrite(0, &h, sizeof h)) return -1;
    }
  }
  if (!img) {
    img = hal::ota::spareMap(kCacheImageOffset, h.image_size);
    if (!img || crc32(img, h.image_size) != h.image_crc) return -1;
  }
  hal::log("[java] '%s': image %u bytes, crc ok\n", h.name, unsigned(h.image_size));
  g_image = img;
  g_image_size = h.image_size;
  loader::Module m;
  const auto *runtime = library::find("j2me");
  if (!runtime || runtime->manifest.kind != ARC_KIND_SYSTEM) return -1;
  FILE *file = volumes::disk(runtime->card).openRead(runtime->path.c_str());
  if (!file) return -1;
  const auto error = loader::loadJavaRuntime(file, runtime->size, caps::displayModes(),
                                            kCacheImageOffset + h.image_size, m);
  fclose(file);
  if (error != loader::Error::None) {
    hal::log("[java] runtime: %s\n", loader::errorName(error));
    if (error == loader::Error::NoDataMemory) return ARC_JAVA_NO_MEMORY;
    return -1;
  }
  g_runtime = m.entry;
  strncpy(m.name, g.id.c_str(), sizeof m.name - 1);
  m.entry = gameMain;
  m.info.manifest = g.manifest;
  const int code = runner::run(m, 12 * 1024, ARC_JAVA_NO_MEMORY);
  hal::log("[java] exit %d, %u frames\n", code, unsigned(g_frames));
  sysapp::setJavaHost(nullptr);
  while (g_allocations) release(g_allocations + 1);
  hal::freeMem(m.data);
  g_runtime = nullptr;
  std::vector<uint8_t>().swap(g_mono);
  std::vector<uint16_t>().swap(g_palette);
  std::vector<uint8_t>().swap(g_levels);
  g_image = nullptr;
  return code;
}

}  // namespace arclet::j2me_host
