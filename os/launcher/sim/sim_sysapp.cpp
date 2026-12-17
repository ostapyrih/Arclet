// System apps in the simulator: the kernel's ArcSystemApi (os/kernel/sysapp.cpp) and the
// launcher's widgets over the pretend store of sim_host.h. os/tools/sim_build.py adds this
// for a module with "kind": "system"; the simulator's system_app hook finds it.
#include "engine/api.h"
#include "kernel/sysapp.h"
#include "launcher/sim/sim_host.h"

namespace {
// The launcher ticks the pretend world from navigation(); an app's menus do not call it,
// so here the world follows the simulator's clock.
class AppSimHost : public arclet::launcher::sim::SimHost {
  void advance() {
    const uint32_t now = arclet::launcher::sim::g_sys->millis() * 60 / 1000;
    if (now == frame) return;
    frame = now;
    tick();
  }
  std::string name_ = "Arclet 1";
  arclet::identity::Reply reply_;
  uint32_t asked_at_ = 0;

 public:
  arclet::launcher::StoreInfo store() override { return advance(), st; }
  arclet::launcher::NetInfo net() override { return advance(), n; }
  arclet::launcher::NetInfo::State netState() override { return advance(), n.state; }
  arclet::launcher::PadInfo pad() override { return advance(), pd; }
  arclet::launcher::UpdateInfo update() override { return advance(), u; }

  // ARCLET_SIM_NETWORK=online: signed in as the owner; =guest: as somebody else.
  std::string consoleName() override { return name_; }
  bool idLinked() override { return getenv("ARCLET_SIM_NETWORK") != nullptr; }
  bool idSubmit(const arclet::identity::Request &q) override {
    reply_ = {};
    reply_.status = 200;
    reply_.owner = strcmp(getenv("ARCLET_SIM_NETWORK"), "guest") != 0;
    if (q.action == "rename") {
      printf("[launcher] console renamed to '%s'\n", q.text.c_str());
      name_ = q.text;
    }
    reply_.value = name_;
    asked_at_ = frame;
    return true;
  }
  bool idTake(arclet::identity::Reply &reply) override {
    advance();
    if (frame - asked_at_ < 20) return false;
    reply = reply_;
    return true;
  }
  bool canFormatCard() override { return true; }
  bool formatCard() override { return printf("[launcher] card formatted\n") > 0; }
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
