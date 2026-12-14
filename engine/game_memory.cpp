#include "engine/game_memory.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <new>

namespace arclet::engine {
namespace {
size_t remaining(size_t total, size_t used) { return total > used ? total - used : 0; }
}

struct alignas(max_align_t) GameMemory::Block {
  Block *prev;
  Block *next;
  size_t bytes;
  bool external;
  Kind kind;
};

void GameMemory::begin(Backend backend, size_t internal_reserve) {
  backend_ = backend;
  reserve_ = internal_reserve;
  stats_ = {};
  for (auto &usage : usage_) usage = {};
  size_t free, largest;
  backend_.space(false, free, largest);
  stats_.internal.limit = remaining(free, reserve_);
  backend_.space(true, free, largest);
  stats_.external.limit = free;
}

void GameMemory::end() {
  while (head_) release(head_ + 1);
  backend_ = {};
}

void GameMemory::space(bool external, size_t &available, size_t &largest) const {
  available = largest = 0;
  if (!backend_.space) return;
  const auto &pool = external ? stats_.external : stats_.internal;
  backend_.space(external, available, largest);
  available = std::min(remaining(pool.limit, pool.used), remaining(available, external ? 0 : reserve_));
  largest = remaining(std::min(available, largest), sizeof(Block));
}

ArcMemoryStats GameMemory::stats() const {
  auto result = stats_;
  space(false, result.internal.available, result.internal.largest);
  space(true, result.external.available, result.external.largest);
  return result;
}

void *GameMemory::allocateIn(size_t bytes, bool external, Kind kind, int &failure) {
  size_t available, largest;
  space(external, available, largest);
  if (bytes > remaining(available, sizeof(Block))) {
    failure = ARC_MEMORY_BUDGET;
    return nullptr;
  }
  if (bytes > largest) {
    failure = ARC_MEMORY_CONTIGUOUS;
    return nullptr;
  }
  auto *block = static_cast<Block *>(backend_.allocate(bytes + sizeof(Block), external));
  if (!block) {
    failure = ARC_MEMORY_ALLOCATOR;
    return nullptr;
  }
  new (block) Block{nullptr, head_, bytes, external, kind};
  if (head_) head_->prev = block;
  head_ = block;
  auto &pool = external ? stats_.external : stats_.internal;
  pool.used += bytes + sizeof(Block);
  pool.peak = std::max(pool.used, pool.peak);
  auto &usage = usage_[static_cast<size_t>(kind)];
  usage.used += bytes;
  usage.peak = std::max(usage.used, usage.peak);
  return block + 1;
}

void *GameMemory::allocate(size_t bytes, bool prefer_external, Kind kind) {
  if (!bytes) return nullptr;
  int failure = ARC_MEMORY_OK;
  if (prefer_external) {
    if (void *ptr = allocateIn(bytes, true, kind, failure)) return ptr;
  }
  if (void *ptr = allocateIn(bytes, false, kind, failure)) return ptr;
  stats_.failed_size = bytes;
  stats_.failure = failure;
  return nullptr;
}

void *GameMemory::allocateExternal(size_t bytes, Kind kind) {
  if (!bytes) return nullptr;
  int failure = ARC_MEMORY_OK;
  if (void *ptr = allocateIn(bytes, true, kind, failure)) return ptr;
  stats_.failed_size = bytes;
  stats_.failure = failure;
  return nullptr;
}

void GameMemory::release(void *ptr) {
  if (!ptr) return;
  auto *block = static_cast<Block *>(ptr) - 1;
  if (block->next) block->next->prev = block->prev;
  if (block->prev) block->prev->next = block->next;
  else head_ = block->next;
  auto &pool = block->external ? stats_.external : stats_.internal;
  pool.used -= block->bytes + sizeof(Block);
  usage_[static_cast<size_t>(block->kind)].used -= block->bytes;
  backend_.release(block);
}

void *GameMemory::resize(void *ptr, size_t bytes, bool prefer_external, Kind kind) {
  if (!ptr) return allocate(bytes, prefer_external, kind);
  if (!bytes) { release(ptr); return nullptr; }
  const auto *block = static_cast<const Block *>(ptr) - 1;
  if (bytes == block->bytes) return ptr;
  void *replacement = allocate(bytes, prefer_external, block->kind);
  if (!replacement) return nullptr;
  memcpy(replacement, ptr, std::min(bytes, block->bytes));
  release(ptr);
  return replacement;
}

}  // namespace arclet::engine
