// The launcher as a simulator "game" (os/tools/sim_build.py launcher): same code as on
// the console, with a desktop LauncherHost (sim_host.h). Picking a game only logs it.
#include "launcher/sim/player_host.h"

using namespace arclet::launcher;
using arclet::launcher::sim::PlayerHost;
using arclet::launcher::sim::SimHost;

namespace {
using arclet::Profiles;

// Exercise the firmware's Java pre-launch screen without running a MIDlet.
struct JavaHost : SimHost {
  std::string scenario;
  explicit JavaHost(const char *mode) : scenario(mode) {
    if (scenario == "offline") n = {};
    if (scenario != "missing") {
      ArcManifest runtime{};
      strcpy(runtime.id, "j2me");
      runtime.kind = ARC_KIND_SYSTEM;
      runtime.game_version = scenario == "current" ? 0x000102 : 0x000101;
      games.emplace_back(runtime, 10000);
    }
  }
  bool appInstalled(const std::string &id) override {
    return (id == "j2me" && scenario != "missing") || SimHost::appInstalled(id);
  }
  StoreInfo store() override {
    auto info = SimHost::store();
    if (info.state == StoreInfo::READY) {
      auto java = storeGame("j2me", "Java ME", "Java ME", "0.1.2", 0x000102, 12000, "system", "", "");
      java.system = true;
      if (scenario == "incompatible") java.missing = "newer system";
      if (scenario == "failed") info.error = "catalog download failed";
      info.games.push_back(java);
    }
    return info;
  }
};
}  // namespace

extern "C" int game_main(const SystemApi *sys) {
  sim::g_sys = sys;
  if (const char *mode = getenv("ARCLET_SIM_JAVA")) {
    JavaHost java(mode);
    const bool ready = prepareJavaRuntime(sys, java);
    printf("[launcher] java %s at frame %u\n", ready ? "ready" : "cancelled", unsigned(java.frame));
    return ready ? 0 : 1;
  }
  PlayerHost host;
  if (const char *m = getenv("ARCLET_SIM_MESSAGE")) host.msg = m;
  for (;;) {
    const std::string id = run(sys, host);
    printf("[launcher] start %s\n", id.c_str());
    host.last = id;
    host.write(Profiles::key("last", host.players.active), id);
  }
}
