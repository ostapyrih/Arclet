// System apps in the simulator: the kernel's ArcSystemApi (os/kernel/sysapp.cpp) and the
// launcher's widgets over the pretend store of sim_host.h. os/tools/sim_build.py adds this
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

extern const void *(*arclet_sim_system_app)();  // os/sim/sim_main.cpp

namespace {
// The module's own "permissions" (sim_build.py), or fewer for a test.
uint32_t permissions() {
  const char *less = getenv("ARCLET_SIM_PERMISSIONS");
  return less ? uint32_t(atoi(less)) : uint32_t(ARCLET_SIM_APP_PERMISSIONS);
}

const void *systemApp() {
  static AppSimHost *host = nullptr;
  if (!host) {
    arclet::launcher::sim::g_sys = &arclet::engine::api();
    host = new AppSimHost;
    arclet::sysapp::begin(*host, true);
    arclet::sysapp::open(permissions());
  }
  return arclet::sysapp::api();
}
// Registers before main() builds the platform.
const bool registered = (arclet_sim_system_app = systemApp, true);
}  // namespace
