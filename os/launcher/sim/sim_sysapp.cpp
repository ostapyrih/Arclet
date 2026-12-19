// System apps in the simulator: the kernel's ArcSystemApi (os/kernel/sysapp.cpp) and the
// launcher's widgets over the pretend store of sim_host.h. os/tools/sim_build.py adds this
// for a module with "kind": "system"; the simulator's system_app hook finds it.
#include "engine/api.h"
#include "kernel/sysapp.h"
#include "launcher/sim/player_host.h"

namespace {
// The launcher ticks the pretend world from navigation(); an app's menus do not call it,
// so here the world follows the simulator's clock.
class AppSimHost : public arclet::launcher::sim::PlayerHost {
  void advance() {
    const uint32_t now = arclet::launcher::sim::g_sys->core->millis() * 60 / 1000;
    if (now == frame) return;
    frame = now;
    tick();
  }

 public:
  arclet::launcher::StoreInfo store() override { return advance(), st; }
  arclet::launcher::NetInfo net() override { return advance(), n; }
  arclet::launcher::NetInfo::State netState() override { return advance(), n.state; }
  arclet::launcher::PadInfo pad() override { return advance(), pd; }
  arclet::launcher::UpdateInfo update() override { return advance(), u; }

  bool idSubmit(const arclet::identity::Request &q) override { return advance(), PlayerHost::idSubmit(q); }
  bool idTake(arclet::identity::Reply &reply) override { return advance(), PlayerHost::idTake(reply); }
  bool canFormatCard() override { return true; }
  bool formatCard() override { return printf("[launcher] card formatted\n") > 0; }
};
}  // namespace

extern const ArcInterface *(*arclet_sim_system_app)();  // os/sim/sim_main.cpp

namespace {
// The module's own "permissions" (sim_build.py), or fewer for a test.
uint32_t permissions() {
  const char *less = getenv("ARCLET_SIM_PERMISSIONS");
  return less ? uint32_t(atoi(less)) : uint32_t(ARCLET_SIM_APP_PERMISSIONS);
}

const ArcInterface *systemApp() {
  static AppSimHost *host = nullptr;
  if (!host) {
    arclet::launcher::sim::g_sys = &arclet::engine::sys();
    host = new AppSimHost;
    arclet::sysapp::begin(*host, true);
    // ARCLET_SIM_ARGUMENT: another app opened this one with launch_with().
    if (const char *argument = getenv("ARCLET_SIM_ARGUMENT")) {
      arclet::sysapp::open(ARC_PERM_LAUNCH);
      reinterpret_cast<const ArcSystemApi *>(arclet::sysapp::api())->launch_with("", argument);
      arclet::sysapp::close();
    }
    atexit([] {
      const auto id = arclet::sysapp::takeLaunch();
      if (!id.empty()) printf("[launcher] next: %s\n", id.c_str());
    });
    arclet::sysapp::open(permissions());
  }
  return arclet::sysapp::api();
}
// Registers before main() builds the platform.
const bool registered = (arclet_sim_system_app = systemApp, true);
}  // namespace
