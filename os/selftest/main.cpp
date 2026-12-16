// Probe module of the update self-check (kernel.cpp, probeLoader). The firmware loads and
// runs it once after a system update, before it confirms the new slot. It never appears in
// the library. It uses what real games need from the loader: code in executable RAM,
// initialised data, zeroed bss and a relocated pointer from data to code.
#include <arclet/system_api.h>

static int twice(int v) { return v * 2; }

static int (*volatile g_function)(int) = twice;  // needs a relocation
static volatile int g_data = 21;
static volatile int g_bss[8];

extern "C" int game_main(const SystemApi *) {
  for (int v : g_bss)
    if (v) return -1;
  g_bss[7] = g_function(g_data);
  return g_bss[7];  // kSelfTestResult
}
