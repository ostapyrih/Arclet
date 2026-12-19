// Phase 2 experiment. The cache owns immutable sprites, not general allocations.
#include <arclet/block_codec.h>
#include <arclet/system_api.h>
#include <stdio.h>
#include <string.h>

#include "fixture.h"

namespace {
constexpr unsigned kSpriteBytes = 32;
constexpr unsigned kRawBytes = kSprites * kSpriteBytes;
constexpr unsigned kSlots = 4;
constexpr unsigned kFrames = kSprites * 4;
constexpr unsigned kWindow = 8;
static_assert(kRawBytes <= UINT16_MAX, "sprite offsets must fit in the index");
static_assert(kSprites > 0 && kSprites <= UINT8_MAX, "sprite IDs must fit in the eviction slots");

class SpriteCache {
 public:
  explicit SpriteCache(const ArcSys *sys) : sys_(sys) {}
  ~SpriteCache() { if (arena_) sys_->memory->free(arena_); }

  bool init() {
    mapped_ = sys_->resources->map();
    if (kMode == Mode::Mapped) return mapped_ != nullptr;
    if (mapped_) return false;  // The read/eviction baselines must use the file path.
    if (kMode == Mode::Raw || kMode == Mode::Evict) {
      arena_ = allocate(kMode == Mode::Raw ? kRawBytes : kSlots * kSpriteBytes);
      return arena_ && (kMode == Mode::Evict || read(0, arena_, kRawBytes));
    }
    // Measure, then fill the final allocation. Both passes read bounded batches;
    // the raw sheet and a replacement arena are never resident in the heap.
    unsigned size;
    if (!packSprites(kRawBytes, size)) return false;
    arena_ = allocate(kIndexBytes + kSpriteBytes + size);
    if (!arena_) return false;
    index()[0] = 0;
    unsigned written;
    return packSprites(size, written) && written == size;
  }

  // One borrowed view at a time. Even another read of the same ID cannot
  // overwrite the decode buffer or evict a slot while the view is borrowed.
  const uint8_t *open(unsigned id, unsigned offset, unsigned size) {
    if (open_ || id >= kSprites || offset > kSpriteBytes || size > kSpriteBytes - offset)
      return nullptr;
    const uint8_t *bytes;
    switch (kMode) {
      case Mode::Mapped: bytes = mapped_ + id * kSpriteBytes; break;
      case Mode::Raw: bytes = arena_ + id * kSpriteBytes; break;
      case Mode::Packed: {
        const unsigned start = index()[id], stored = index()[id + 1] - start;
        bytes = payload() + start;
        if (stored != kSpriteBytes) {
          if (!arclet::block_codec::decode(bytes, stored, scratch(), kSpriteBytes)) return nullptr;
          bytes = scratch();
          ++restores;
        }
        break;
      }
      case Mode::Evict: {
        const unsigned slot = id % kSlots;
        auto *buffer = arena_ + slot * kSpriteBytes;
        if (slots_[slot] != id + 1) {
          slots_[slot] = 0;
          if (!read(id * kSpriteBytes, buffer, kSpriteBytes)) return nullptr;
          slots_[slot] = id + 1;
          ++restores;
        }
        bytes = buffer;
        break;
      }
    }
    open_ = true;
    return bytes + offset;
  }

  void close() { open_ = false; }

  unsigned packed = 0, restores = 0;

 private:
  static constexpr unsigned kIndexBytes = (kSprites + 1) * sizeof(uint16_t);
  static constexpr unsigned kBatchSprites = 8;

  bool packSprites(unsigned capacity, unsigned &used) {
    uint8_t batch[kBatchSprites * kSpriteBytes];
    uint8_t encoded[kSpriteBytes];
    used = 0;
    for (unsigned first = 0; first < kSprites; first += kBatchSprites) {
      const unsigned remaining = kSprites - first;
      const unsigned count = remaining < kBatchSprites ? remaining : kBatchSprites;
      if (!read(first * kSpriteBytes, batch, count * kSpriteBytes)) return false;
      for (unsigned i = 0; i < count; ++i) {
        const uint8_t *raw = batch + i * kSpriteBytes;
        const unsigned size = arclet::block_codec::encode(raw, kSpriteBytes, encoded);
        if (size > capacity - used) return false;
        if (arena_) {
          const bool compressed = size < kSpriteBytes;
          memcpy(payload() + used, compressed ? encoded : raw, size);
          packed += compressed;
          index()[first + i + 1] = used + size;
        }
        used += size;
      }
    }
    return true;
  }

  uint8_t *allocate(unsigned bytes) { return static_cast<uint8_t *>(sys_->memory->alloc(bytes, 0)); }
  uint16_t *index() const { return reinterpret_cast<uint16_t *>(arena_); }
  uint8_t *scratch() const { return arena_ + kIndexBytes; }
  uint8_t *payload() const { return scratch() + kSpriteBytes; }
  bool read(unsigned offset, uint8_t *buf, unsigned size) const {
    return sys_->resources->read(offset, buf, size) == int32_t(size);
  }

  const ArcSys *sys_;
  uint8_t *arena_ = nullptr;
  const uint8_t *mapped_ = nullptr;
  uint8_t slots_[kSlots] = {};
  bool open_ = false;
};
}

extern "C" int game_main(const ArcSys *sys) {
  constexpr unsigned caps = ARC_CAP_PACKAGE_RESOURCES | ARC_CAP_GAME_MEMORY;
  if ((sys->core->caps()->flags & caps) != caps || sys->resources->size() != kRawBytes) return -2;
  if (sys->gfx_begin(sys->display_class() == ARC_DISPLAY_MONO ? ARC_GFX_MONO : ARC_GFX_COLOR16))
    return -3;
  ArcMemoryStats before, loaded;
  sys->memory->stats(&before);
  uint32_t access[kFrames], draw[kFrames];
  bool restored[kFrames];
  uint32_t checksum = 2166136261u;
  char line[160];
  {
    SpriteCache cache(sys);
    const uint32_t start = sys->core->micros();
    if (!cache.init()) return -4;
    const uint32_t init = sys->core->micros() - start;
    sys->memory->stats(&loaded);
    if (loaded.external.used != before.external.used ||
        cache.open(kSprites, 0, 1) || cache.open(0, kSpriteBytes - 1, 2)) return -5;
    for (unsigned frame = 0; frame < kFrames; ++frame) {
      // Walking scan with a short backtrack: all sprites are visited, with
      // repeated IDs close enough for the four-slot eviction cache to get hits.
      const unsigned step = frame / 4;
      const unsigned id = (step + frame % 2) % kSprites;
      const unsigned offset = frame % 4 >= 2 ? kWindow : 0;
      // Recover before drawing; the renderer holds the view until it is done.
      const unsigned previous_restores = cache.restores;
      const uint32_t recovery = sys->core->micros();
      const uint8_t *sprite = cache.open(id, offset, kSpriteBytes - offset);
      access[frame] = sys->core->micros() - recovery;
      restored[frame] = cache.restores != previous_restores;
      if (!sprite || cache.open((id + 1) % kSprites, 0, 1)) return -6;
      const uint32_t render = sys->core->micros();
      sys->gfx->clear(0);
      for (unsigned column = offset; column < kSpriteBytes; ++column) {
        const uint8_t pixels = sprite[column - offset];
        checksum = (checksum ^ pixels) * 16777619u;
        for (unsigned bit = 0; bit < 8; ++bit) {
          if (pixels & (1u << bit)) sys->gfx->pixel(column % 16, column / 16 * 8 + bit, 1);
        }
      }
      cache.close();
      sys->gfx->end_frame();
      draw[frame] = sys->core->micros() - render;
      sys->core->delay_ms(5);
    }
    snprintf(line, sizeof line, "heapbench result %u %u %u %u %u %u %u",
             unsigned(checksum), unsigned(loaded.internal.used - before.internal.used),
             unsigned(loaded.internal.peak), unsigned(before.internal.used), unsigned(init),
             cache.packed, cache.restores);
    sys->core->log(line);
    for (unsigned i = 0; i < kFrames; ++i) {
      snprintf(line, sizeof line, "heapbench sample %u %u %u",
               unsigned(access[i]), unsigned(draw[i]), unsigned(restored[i]));
      sys->core->log(line);
    }
    sys->core->log("heapbench HOME");
    while (!sys->core->should_exit()) sys->core->delay_ms(5);
  }
  ArcMemoryStats after;
  sys->memory->stats(&after);
  return after.internal.used == before.internal.used ? 0 : -7;
}
