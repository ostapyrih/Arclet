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

// The watchdog is a small task of its own on the system core. It only waits for the game to
// return, watches HOME and stops a game that does not leave; nothing the kernel does next to
// a running module can delay it. Started once at boot; no module runs without it.
bool beginWatchdog();

// Blocks the caller until the game returns or is stopped after HOME.
// Returns the game's exit code (-1 if it was stopped). `background` is called from the
// calling task while the module runs; it shares the game core and must return quickly.
struct LaunchStatus {
  enum Error { Ok, TaskMemory, HeapBudget };
  Error error = Ok;
  bool stopped = false;  // it did not return by itself after HOME
};
int run(const loader::Module &m, uint32_t stack_bytes = kNativeGameStackBytes, int no_task_memory = -1,
        LaunchStatus *status = nullptr, void (*background)() = nullptr);

}  // namespace arclet::runner
