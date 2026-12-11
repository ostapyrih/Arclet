// The launcher as a simulator "game" (studio/sim_build.py launcher): same code as on
// the console, with a desktop LauncherHost (sim_host.h). Picking a game only logs it.
#include "launcher/sim/sim_host.h"

using namespace arclet::launcher;
using arclet::launcher::sim::SimHost;

extern "C" int game_main(const SystemApi *sys) {
  sim::g_sys = sys;
  SimHost host;
  if (const char *m = getenv("ARCLET_SIM_MESSAGE")) host.msg = m;
  for (;;) {
    const std::string id = run(sys, host);
    printf("[launcher] start %s\n", id.c_str());
    host.last = id;
  }
}
