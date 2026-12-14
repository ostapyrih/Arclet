#pragma once

#include <arclet/memory.h>
#include <cstdint>

namespace arclet::engine {

// Single worker owns the heap while the game runs. Its supervisor may reclaim
// it only after stopping the worker and draining consumers of game buffers.
class GameMemory {
public:
  struct Backend {
    void *(*allocate)(size_t bytes, bool external);
    void (*release)(void *);
    void (*space)(bool external, size_t &available, size_t &largest);
  };
  enum class Kind : uint8_t { Other, JavaHeap, JavaNative, JavaDecode, Count };
  // Requested payload bytes. The pool totals also include allocation headers.
  struct Usage { size_t used, peak; };

  void begin(Backend backend, size_t internal_reserve);
  void end();
  bool active() const { return backend_.space != nullptr; }
  void *allocate(size_t bytes, bool prefer_external, Kind kind = Kind::Other);
  void *allocateExternal(size_t bytes, Kind kind = Kind::Other);
  void release(void *ptr);
  void *resize(void *ptr, size_t bytes, bool prefer_external, Kind kind = Kind::Other);
  Usage usage(Kind kind) const { return usage_[static_cast<size_t>(kind)]; }
  ArcMemoryStats stats() const;
  void space(bool external, size_t &available, size_t &largest) const;

private:
  struct Block;
  Block *head_ = nullptr;
  Backend backend_{};
  size_t reserve_ = 0;
  ArcMemoryStats stats_{};
  Usage usage_[static_cast<size_t>(Kind::Count)]{};

  void *allocateIn(size_t bytes, bool external, Kind kind, int &failure);
};

}  // namespace arclet::engine
