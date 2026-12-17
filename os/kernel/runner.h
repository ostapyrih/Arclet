// Runs a loaded module in its own task on the game core.
#pragma once
#include "engine/game_memory.h"
#include "kernel/loader/loader.h"

namespace arclet::runner {

#ifdef ARCLET_STUDIO_QEMU
inline uint32_t homeStart = 0;
#endif
bool connectMatch(const char *ticket, const std::string &host);
void closeMatch();
void bindEngine();  // the engine's platform hooks (also used by the launcher)

// Provisional internal-RAM floor, pending the board and radio measurements.
inline constexpr size_t kSystemMemoryReserve = 8 * 1024;
inline constexpr uint32_t kNativeGameStackBytes = 8192;
void *allocate(size_t bytes, int prefer_external);
void *allocateTagged(size_t bytes, bool prefer_external, engine::GameMemory::Kind kind);
void *allocateExternal(size_t bytes, engine::GameMemory::Kind kind);
void *resize(void *ptr, size_t bytes, int prefer_external);
void *resizeTagged(void *ptr, size_t bytes, bool prefer_external, engine::GameMemory::Kind kind);
void release(void *ptr);
void memoryStats(ArcMemoryStats *stats);

// Blocks the caller until the game returns or is stopped after HOME.
// Returns the game's exit code (-1 if it was stopped). `background` is called from the
// supervising loop while the module runs; it must return quickly, HOME waits for it.
struct LaunchStatus {
  enum Error { Ok, TaskMemory, HeapBudget };
  Error error = Ok;
  bool stopped = false;  // it did not return by itself after HOME
};
int run(const loader::Module &m, uint32_t stack_bytes = kNativeGameStackBytes, int no_task_memory = -1,
        LaunchStatus *status = nullptr, void (*background)() = nullptr);

}  // namespace arclet::runner
