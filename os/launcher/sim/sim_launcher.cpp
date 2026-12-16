// The launcher as a simulator "game" (os/tools/sim_build.py launcher): same code as on
// the console, with a desktop LauncherHost (sim_host.h). Picking a game only logs it.
#include "launcher/sim/sim_host.h"

using namespace arclet::launcher;
using arclet::launcher::sim::SimHost;

namespace {
using arclet::Profiles;

// Launcher simulations use the same persistent --saves directory across runs.
struct PlayerHost : SimHost {
  Profiles players;
  std::string savedByPlayer[Profiles::limit] = {"ardubreakout"};

  static std::string read(const std::string &key) {
    char buf[64];
    int n = sim::g_sys->named_save_read(key.c_str(), 0, buf, sizeof buf);
    return n > 0 ? std::string(buf, n) : "";
  }
  static bool write(const std::string &key, const std::string &value) {
    return arc_save_write(sim::g_sys, key.c_str(), value.data(), value.size()) == 0;
  }
  PlayerHost() {
    players.load(read);
    if (!getenv("ARCLET_SIM_LAST")) last = read(Profiles::key("last", players.active));
  }
  // The headless simulator uses synthetic identities only. Never persist passwords.
  arclet::identity::Reply result;
  std::string idKey() const { return Profiles::key("sim_id", players.active); }
  bool idLinked() override { return !read(idKey()).empty(); }
  std::string consoleName() override {
    auto name = read("console_name");
    return name.empty() ? "Arclet 1" : name;
  }
  bool idSubmit(const arclet::identity::Request &q) override {
    using arclet::identity::Op;
    auto mode = getenv("ARCLET_SIM_NETWORK");
    if (!mode || strcmp(mode, "online")) return false;
    result = {};
    result.status = 200;
    result.owner = players.active == 0;
    switch (q.op) {
      case Op::Lobby: return false; // no real credentials in launcher fixtures
      case Op::Links:
        result.nick = read(idKey());
        if (result.owner) for (int i = 1; i < Profiles::limit; ++i) {
          auto name = read(Profiles::key("sim_id", i));
          if (!name.empty()) result.items.emplace_back().nick = name;
        }
        break;
      case Op::Detach: break;
      case Op::ConsoleName:
        if (q.action == "rename") {
          if (!result.owner) result.status = 401;
          else if (q.text.empty() || q.text.size() > 48) result.status = 409;
          else if (!write("console_name", q.text)) result.status = 507;
        }
        result.value = consoleName();
        break;
      case Op::Start:
        result.code = "0123abcd";
        result.ticket = "test";
        break;
      case Op::Poll: result.nick = "Studio"; break;
      case Op::Me: result.nick = read(idKey()); break;
      case Op::Social:
        if (q.action == "profile") {
          auto &p = result.items.emplace_back();
          p.nick = q.nick.empty() ? read(idKey()) : q.nick;
          p.state = q.nick.empty() ? "self" : "friend";
          p.avatar = "2";
          p.status = "online";
        }
        break;
      case Op::Package: case Op::Pending: case Op::Sync: case Op::Accept: case Op::Reject: break;
      case Op::Logout: write(idKey(), ""); break;
      default:
        if (q.op == Op::Register || q.op == Op::Recover) result.recovery = std::string(32, 'a');
        result.nick = q.nick;
        write(idKey(), q.nick);
        printf("[launcher] Arclet ID linked to player %d\n", players.active + 1);
    }
    return true;
  }
  bool idTake(arclet::identity::Reply &reply) override { reply = result; return true; }
  Profiles *profiles() override { return &players; }
  bool saveName(int slot, const std::string &name) override {
    return write(Profiles::key("player", slot), name);
  }
  void selectPlayer(int slot) override {
    savedByPlayer[players.active] = saved;
    saved = savedByPlayer[slot];
    players.active = slot;
    last = read(Profiles::key("last", slot));
    printf("[launcher] player %d %s\n", slot + 1, players.names[slot].c_str());
  }
  bool erasePlayer() override {
    int slot = players.active;
    if (!write(idKey(), "") || !write(Profiles::key("last", slot), "") || !saveName(slot, "\x02")) return false;
    saved.clear();
    savedByPlayer[slot].clear();
    players.load(read);
    saved = savedByPlayer[players.active];
    last = read(Profiles::key("last", players.active));
    return true;
  }
  void factoryReset() override {
    SimHost::factoryReset();
    write("console_name", "");
    for (int i = 0; i < Profiles::limit; ++i) {
      write(Profiles::key("player", i), "");
      write(Profiles::key("last", i), "");
      write(Profiles::key("sim_id", i), "");
      savedByPlayer[i].clear();
    }
    players = Profiles{};
    saved.clear();
  }
};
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
