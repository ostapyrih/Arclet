#include "engine/game_memory.h"
#include "engine/gfx.h"

#include <cassert>
#include <cstdlib>
#include <cstring>

using arclet::engine::GameMemory;

namespace {
size_t available[] = {4096, 2048};
size_t largest[] = {512, 2048};
unsigned live;
bool fail;

void *allocate(size_t bytes, bool) {
  if (fail) return nullptr;
  void *ptr = malloc(bytes);
  if (ptr) ++live;
  return ptr;
}

void release(void *ptr) {
  --live;
  free(ptr);
}

void space(bool external, size_t &free, size_t &block) {
  free = available[external];
  block = largest[external];
}
}

int main() {
  using Kind = GameMemory::Kind;
  GameMemory memory;
  memory.begin({allocate, release, space}, 1024);
  auto stats = memory.stats();
  assert(stats.internal.limit == 3072 && stats.external.limit == 2048);
  assert(!memory.allocate(768, false));
  assert(memory.stats().failure == ARC_MEMORY_CONTIGUOUS);

  auto *data = static_cast<unsigned char *>(memory.allocate(128, false, Kind::JavaNative));
  assert(data);
  memset(data, 0xA5, 128);
  fail = true;
  assert(!memory.resize(data, 256, true));
  assert(memory.stats().failure == ARC_MEMORY_ALLOCATOR && live == 1);
  assert(memory.usage(Kind::JavaNative).used == 128 && memory.usage(Kind::JavaNative).peak == 128);
  assert(data[0] == 0xA5 && data[127] == 0xA5);
  fail = false;

  data = static_cast<unsigned char *>(memory.resize(data, 1536, true));
  stats = memory.stats();
  assert(data && data[0] == 0xA5 && data[127] == 0xA5);
  assert(stats.internal.used == 0 && stats.external.used > 1536 && live == 1);
  assert(memory.usage(Kind::JavaNative).used == 1536 && memory.usage(Kind::JavaNative).peak == 1664);

  void *fallback = memory.resize(nullptr, 480, true, Kind::JavaDecode);
  assert(fallback && memory.stats().internal.used > 480);
  assert(memory.usage(Kind::JavaDecode).used == 480);
  available[0] = 1024;  // Wi-Fi or another OS task consumed the remaining DRAM.
  assert(!memory.allocate(1, false));
  assert(memory.stats().failure == ARC_MEMORY_BUDGET);
  assert(!memory.resize(fallback, 0, false) && live == 1);
  assert(memory.usage(Kind::JavaDecode).used == 0 && memory.usage(Kind::JavaDecode).peak == 480);

  memory.end();  // reclaim the intentionally leaked external block
  assert(live == 0 && memory.stats().external.used == 0 && !memory.active());
  assert(memory.usage(Kind::JavaNative).used == 0);
  memory.begin({allocate, release, space}, 1024);
  assert(memory.stats().external.peak == 0 && memory.stats().failed_size == 0);
  assert(memory.usage(Kind::JavaNative).peak == 0 && memory.usage(Kind::JavaDecode).peak == 0);
  memory.end();

  // A monochrome canvas needs two 4 KiB buffers. If only one fits, return it.
  available[1] = largest[1] = 6 * 1024;
  static GameMemory canvas_memory;
  canvas_memory.begin({allocate, release, space}, 1024);
  const auto allocate_frame = [](size_t bytes) { return canvas_memory.allocate(bytes, true); };
  const auto release_frame = [](void *ptr) { canvas_memory.release(ptr); };
  assert(arclet::engine::gfxBegin(ARC_GFX_MONO, ARC_DISPLAY_MONO, allocate_frame, release_frame) == -1);
  assert(!arclet::engine::gfxActive() && live == 0 && canvas_memory.stats().external.used == 0);
  canvas_memory.end();
  available[1] = largest[1] = 12 * 1024;
  canvas_memory.begin({allocate, release, space}, 1024);
  assert(arclet::engine::gfxBegin(ARC_GFX_MONO, ARC_DISPLAY_MONO, allocate_frame, release_frame) == 0);
  arclet::engine::gfxShutdown();
  canvas_memory.end();
  assert(live == 0);
}
