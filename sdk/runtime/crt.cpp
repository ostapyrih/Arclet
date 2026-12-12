// Module start-up code, linked into every .arc: the loader calls __arc_entry,
// which runs C++ global constructors and then the game's game_main().
#include <arclet/system_api.h>
#include <stddef.h>

extern "C" {
typedef void (*InitFn)(void);
extern InitFn __init_array_start[];
extern InitFn __init_array_end[];

const SystemApi *arc_sys;
int game_main(const SystemApi *sys);

__attribute__((section(".entry.text"), used)) int __arc_entry(const SystemApi *sys) {
  arc_sys = sys;
  for (InitFn *f = __init_array_start; f < __init_array_end; f++) (*f)();
  return game_main(sys);
}

// C++ support without a C++ runtime library.
void __cxa_pure_virtual(void) { arc_sys->log("pure virtual call"); for (;;) arc_sys->delay_ms(1000); }
int atexit(void (*)(void)) { return 0; }  // modules never run global destructors
void *__dso_handle = 0;
}

__attribute__((weak)) void operator delete(void *) noexcept {}
__attribute__((weak)) void operator delete(void *, size_t) noexcept {}
