// Runs a J2ME game on the Java machine (apps/j2me/vm, apps/j2me/midp). The VM is part of
// the firmware, so its code stays in flash; the game's linked image is mapped from the
// spare system slot, so only the Java heap and thread stacks take RAM.
#include "kernel/j2me.h"

#include <string.h>

#include <deque>

#include "apps/j2me/cache.h"
#include "apps/j2me/midp/midp.h"
#include "apps/j2me/vm/inflate.h"
#include "apps/j2me/vm/vm.h"
#include "boards/board.h"
#include "hal/devices.h"
#include "engine/gfx.h"
#include "hal/hal.h"
#include "hal/ota.h"
#include "kernel/caps.h"
#include "kernel/runner.h"

namespace arclet::j2me_host {

using namespace arclet::j2me;

namespace {

bool readHeader(CacheHeader &h) {
  return hal::ota::spareRead(0, &h, sizeof h) && h.magic == kCacheMagic && h.version == kCacheVersion &&
         h.image_size >= sizeof(ImageHeader) && h.image_size <= hal::ota::slotSize() - kCacheImageOffset;
}

// ---- the game task's state (one game at a time)
const SystemApi *g_api = nullptr;
std::deque<int> g_events;
uint32_t g_last_buttons = 0;
std::vector<uint8_t> g_mono;      // 1024-byte frame for mono displays
std::vector<uint16_t> g_palette;  // RGB332 -> RGB565 for colour displays
std::vector<uint8_t> g_levels;
const uint8_t *g_image = nullptr;
size_t g_image_size = 0;
std::string g_out;  // System.out, a line at a time to the log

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
  const ArcCaps &caps = *api->caps();
  const bool color = caps.display_class == ARC_DISPLAY_COLOR;
  MidpHost mh;
  mh.color = color;
  mh.width = color ? 240 : 128;  // colour: a phone-like 240x240 at most, scaled by the display
  mh.height = color ? 240 : 64;
  if (color) {
    mh.width = std::min<int>(mh.width, caps.display_w);
    mh.height = std::min<int>(mh.height, caps.display_h);
  }
  mh.font = [](int s) { return g_api->font_builtin(s == 0 ? ARC_FONT_SMALL : s == 2 ? ARC_FONT_LARGE : ARC_FONT_MAIN); };
  mh.next_event = [] {
    poll();
    if (g_events.empty()) return 0;
    const int e = g_events.front();
    g_events.pop_front();
    return e;
  };
  mh.buttons = [] {
    poll();
    return g_last_buttons;
  };
  mh.should_exit = [] { return g_api->should_exit() != 0; };
  if (color) {
    g_palette.resize(256);
    g_levels.resize(256);
    for (int i = 0; i < 256; i++) {
      const uint32_t c = rgb332ToRgb(uint8_t(i));
      g_palette[size_t(i)] = uint16_t(((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x1F));
      g_levels[size_t(i)] = rgb332Level(uint8_t(i));
    }
    mh.present = [](const uint8_t *px, int w, int h) {
      engine::FrameRef f;
      f.pixels = px;
      f.w = w;
      f.h = h;
      f.bpp = 8;
      f.palette = g_palette.data();
      f.mono_levels = g_levels.data();
      if (board().display) board().display->presentFrame(f);
    };
  } else {
    g_mono.assign(1024, 0);
    mh.present = [](const uint8_t *px, int w, int h) {
      rgb332ToMono(px, w, h, g_mono.data());
      g_api->present_mono(g_mono.data());
    };
  }
  mh.vibrate = [](int ms) {
    if (g_api->rumble) g_api->rumble(uint32_t(ms));
  };

  Program p;
  if (!p.open(g_image, g_image_size)) {
    api->log("j2me: bad image");
    return -1;
  }
  Host h;
  h.millis = [] { return g_api->millis(); };
  h.idle = [](uint32_t ms) { g_api->delay_ms(ms ? ms : 1); };
  h.out = [](int fd, uint8_t b) {
    (void)fd;
    if (b == '\n' || g_out.size() > 200) {
      hal::log("[java] %s\n", g_out.c_str());
      g_out.clear();
    } else {
      g_out += char(b);
    }
  };
  Vm::Options o;
  // The heap: what is left after the screen buffers, a margin for the system and the
  // VM's own tables. Thread stacks come on top (4 KB each).
  const hal::MemInfo m = hal::memInfo();
  const uint32_t margin = 40 * 1024;
  uint32_t heap = m.data_largest > margin ? uint32_t(m.data_largest - margin) : 0;
  heap = std::min<uint32_t>(heap, 4 * 1024 * 1024) & ~7u;
  o.heap_bytes = heap;
  o.stack_slots = 1024;
  hal::log("[java] heap %u KB (largest DRAM block %u KB), screen %dx%d %s\n", unsigned(heap / 1024),
           unsigned(m.data_largest / 1024), mh.width, mh.height, color ? "colour" : "mono");
  int code;
  {
    Vm vm(p, h, o);
    vm.user = &mh;
    if (!vm.ready()) {
      api->log("j2me: not enough memory for the Java heap");
      return -1;
    }
    code = vm.runMain("com/arclet/midp/Main");
    hal::log("[java] exit %d, heap free %u of %u\n", code, unsigned(vm.heap().freeBytes()), unsigned(vm.heap().size()));
  }
  if (!g_out.empty()) hal::log("[java] %s\n", g_out.c_str());
  g_out.clear();
  std::vector<uint8_t>().swap(g_mono);
  std::vector<uint16_t>().swap(g_palette);
  std::vector<uint8_t>().swap(g_levels);
  return code;
}

}  // namespace

bool find(library::Game &out) {
  CacheHeader h;
  if (!readHeader(h)) return false;
  out = library::Game();
  out.java = true;
  out.id = "java";
  ArcManifest &mf = out.manifest;
  mf.kind = ARC_KIND_GAME;
  mf.display_modes = ARC_MODE_MONO | ARC_MODE_COLOR;
  strncpy(mf.id, "java", sizeof mf.id - 1);
  strncpy(mf.title_en, h.name[0] ? h.name : "Java game", sizeof mf.title_en - 1);
  strncpy(mf.author, h.vendor, sizeof mf.author - 1);
  out.size = h.image_size;
  return true;
}

int run(const library::Game &g) {
  (void)g;
  CacheHeader h;
  if (!readHeader(h)) return -1;
  const uint8_t *img = hal::ota::spareMap(kCacheImageOffset, h.image_size);
  if (!img) return -1;
  const uint32_t t0 = hal::micros();
  const uint32_t crc = crc32(img, h.image_size);
  hal::log("[java] '%s': image %u bytes, crc %s (%u us)\n", h.name, unsigned(h.image_size),
           crc == h.image_crc ? "ok" : "MISMATCH", unsigned(hal::micros() - t0));
  if (crc != h.image_crc) {
    hal::ota::spareUnmap();
    return -1;
  }
  g_image = img;
  g_image_size = h.image_size;
  loader::Module m;
  strncpy(m.name, "java", sizeof m.name - 1);
  m.entry = gameMain;
  m.info.manifest = g.manifest;
  const int code = runner::run(m, 16 * 1024);
  g_image = nullptr;
  hal::ota::spareUnmap();
  return code;
}

}  // namespace arclet::j2me_host
