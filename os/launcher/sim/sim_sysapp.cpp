// System apps in the simulator: the kernel's ArcSystemApi (os/kernel/sysapp.cpp) and the
// launcher's widgets over the pretend store of sim_host.h. studio/sim_build.py adds this
// for a module with "kind": "system"; the simulator's system_app hook finds it.
#include "engine/api.h"
#include "kernel/sysapp.h"
#include "launcher/sim/sim_host.h"

namespace {
// The launcher ticks the pretend world from navigation(); an app's menus do not call
// it, so the store's own calls move time on instead.
class AppSimHost : public arclet::launcher::sim::SimHost {
 public:
  arclet::launcher::StoreInfo store() override {
    frame++;
    tick();
    return st;
  }
};
}  // namespace

extern const void *(*arclet_sim_system_app)();  // studio/simulator/sim_main.cpp

namespace {
const void *systemApp() {
  static AppSimHost *host = nullptr;
  if (!host) {
    arclet::launcher::sim::g_sys = &arclet::engine::api();
    host = new AppSimHost;
    arclet::sysapp::begin(*host);
    arclet::sysapp::setActive(true);
  }
  return arclet::sysapp::api();
}
// Registers before main() builds the platform.
const bool registered = (arclet_sim_system_app = systemApp, true);
}  // namespace
