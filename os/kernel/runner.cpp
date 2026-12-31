#include "queue_wire.h"
#include "instance_wire.h"
#include <atomic>
#include "engine/match.h"
#include "kernel/devmode.h"
#include "kernel/arclet_network.h"
#include "engine/local_session.h"
#include "hal/net.h"
#include "kernel/network.h"
#include "engine/service_ops.h"
#include "kernel/runner.h"
#include "kernel/playtime.h"
#include "kernel/diagnostics.h"

#include "boards/board.h"
#include "engine/api.h"
#include "engine/game_memory.h"
#include "hal/hal.h"
#include "kernel/caps.h"
#include "kernel/gamepad.h"
#include "kernel/input.h"
#include "kernel/online.h"
#include "kernel/saves.h"
#include "kernel/settings.h"
#include "kernel/studio_link.h"
#include "kernel/sysapp.h"
#include "system/system_app.h"
#include "launcher/launcher.h"
#include "launcher/ui_text.h"
#include "engine/mixer.h"

namespace arclet::runner {

namespace {

// Game time stops while the system holds the game (the gamepad dropped, spec 6.3).
uint32_t g_paused_ms = 0;
std::atomic<bool> g_playHeld{false};
bool g_pad_in_game = false;  // a gamepad was connected during this game
engine::GameMemory game_memory;
const loader::Module *game_module = nullptr;  // published before game task creation
// The stop callback checks this on the game core, where the game cannot enter
// a protected call between the check and suspension.
std::atomic<unsigned> critical_calls{0};
void criticalGameCall(bool entering) {
  if (entering) ++critical_calls;
  else --critical_calls;
}
using engine::CriticalGameCall;

template <auto Function, typename... Args>
auto gameCall(Args... args) {
  CriticalGameCall guard;
  return Function(args...);
}

void memorySpace(bool external, size_t &available, size_t &largest) {
  const auto m = hal::memInfo();
  available = external ? m.psram_free : m.data_free;
  largest = external ? hal::largestExternal() : m.data_largest;
}

uint32_t pMillis() { return hal::millis() - g_paused_ms; }
uint32_t pMicros() { return hal::micros() - g_paused_ms * 1000u; }

// Called from the game task, once a frame: when the gamepad drops mid-game, hold the game
// on a system screen until it is back, a board button is pressed, or HOME.
void holdWhilePadLost() {
  // Settings pair and forget gamepads: losing one there is the player's own doing.
  if (game_module && game_module->info.manifest.kind == ARC_KIND_SYSTEM &&
      (game_module->info.permissions & ARC_PERM_GAMEPAD)) return;
  if (input::sourceConnected(input::Source::Gamepad)) {
    g_pad_in_game = true;
    return;
  }
  if (!g_pad_in_game) return;
  g_pad_in_game = false;
  const bool buttons = input::anyInput();  // the board can take over
  const int lang = settings::get().language;
  gameCall<hal::log>("[pad] lost during the game: paused\n");
  const uint32_t t0 = hal::millis();
  gameCall<engine::mixer::setPaused>(true, t0);
  g_playHeld.store(true, std::memory_order_relaxed);
  engine::showSystemScreen(launcher::uiText(lang, launcher::S_PAD_LOST),
                           launcher::uiText(lang, buttons ? launcher::S_PAD_LOST_HINT_BUTTONS
                                                          : launcher::S_PAD_LOST_HINT));
  bool pressed = false;
  for (;;) {
    hal::delayMs(30);
    input::update();
    if (input::sourceConnected(input::Source::Gamepad) || engine::exitRequested()) break;
    const bool held = buttons && (input::held() & BTN_GAME_MASK);
    if (held) pressed = true;
    else if (pressed) break;  // resume on release, so the press does not reach the game
  }
  if (input::sourceConnected(input::Source::Gamepad)) g_pad_in_game = true;
  gameCall<engine::mixer::setPaused>(false, hal::millis());
  g_paused_ms += hal::millis() - t0;
  g_playHeld.store(false, std::memory_order_relaxed);
  gameCall<hal::log>("[pad] game resumed after %u ms\n", unsigned(hal::millis() - t0));
}

// ---- Platform hooks for the portable engine (engine/api.cpp builds the interface tables).
void pLog(const char *msg) {
  CriticalGameCall guard;
  hal::log("[game] %s\n", msg);
}
uint16_t pButtons() {
  input::update();
  holdWhilePadLost();
  return uint16_t(input::held() & BTN_GAME_MASK);  // HOME is not a game button
}
void pInputInfo(ArcInputInfo *out) {
  const auto c = caps::console();
  out->buttons = c.buttons;
  out->axes = c.axes;
}
int16_t pStick(uint32_t axis) {
  for (int i = 0; i < board().input_count; i++) {
    hal::InputDevice *d = board().inputs[i];
    if (axis < d->axesAvailable()) return d->axis(int(axis));
    axis -= d->axesAvailable();
  }
  return gamepad::axis(int(axis));  // after the board's own sticks
}
void pPresentMono(const uint8_t *f) {
  CriticalGameCall guard;
  if (board().display) board().display->presentMono(f);
}
void pPresentFrame(const engine::FrameRef &f) {
  CriticalGameCall guard;
  if (board().display) board().display->presentFrame(f);
}
Match match;
local::Session session;
const ArcManifest *manifest = nullptr;
bool localActive = false;
bool restoreOnline = false;

void leaveLocal() {
  if (!localActive) return;
  session.close();
  hal::net::localEnd();
  localActive = false;
  if (restoreOnline) network::resume();
}

// The runner owns driver transitions. HOME may stop the game task, including
// while it waits for an HTTPS request to finish and release the radio.
enum class Radio { Idle, Start, Stop };
std::atomic<Radio> radio{Radio::Idle};

void switchRadio() {
  const auto op = radio.load();
  if (op == Radio::Idle) return;
  if (op == Radio::Stop) leaveLocal();
  else {
    restoreOnline = loader::lists(*manifest, ARC_IF_ONLINE) || (online::wantsNet(*manifest) && online::allowed(manifest->id));
    if (restoreOnline) network::pause();
    localActive = hal::net::localBegin();
    if (!localActive && restoreOnline) network::resume();
  }
  radio.store(Radio::Idle);
}

void requestRadio(Radio op) {
  radio.store(op);
  while (radio.load() != Radio::Idle) hal::delayMs(2);
}

uint8_t pendingSession = 0;
bool pendingScoped=false;
char scopedCode[13]{};

Match runtimeCandidate;
bool runtimeConnecting=false;
uint32_t runtimeStart=0;
ArcInstanceResult runtimeAdmission{};

void cancelRuntimeAdmission() {
  runtimeCandidate.finish();
  runtimeConnecting=false;
}
// The same calls answered by Studio over USB (kernel/studio_link.h).
int localSession(int op, ArcLocal &msg) {
  constexpr size_t kExtra = 65;  // a queue ticket or an instance key
  if (op == ARC_OP_SESSION_BEGIN) {
    ArcSessionRequest r{};
    memcpy(&r, msg.data, sizeof r);
    if (pendingSession || !arcSessionActionKnown(r.action) || r.limit > 128) return -1;
    const size_t size = sizeof r + (r.action == ARC_GAME_RPC ? r.limit : r.action >= ARC_QUEUE_JOIN ? kExtra : 0);
    if (!studio_link::request(msg.data, size)) return -1;
    pendingSession = r.action;
    return 0;
  }
  if (!pendingSession) return -1;
  if (runtimeConnecting) {
    ArcLocal packet{};
    const uint32_t now = hal::millis();
    runtimeCandidate.poll(ARC_OP_MATCH_POLL, packet, now);
    if (packet.state == ARC_LOCAL_PLAYING) {
      studio_link::entered(runtimeAdmission.id);  // Studio moves the player only after this
      match.take(runtimeCandidate);
      runtimeConnecting = false;
      pendingSession = 0;
      memcpy(msg.data, &runtimeAdmission, sizeof runtimeAdmission);
      return 200;
    }
    if (packet.state != ARC_LOCAL_LOST && now - runtimeStart < 3500) return 0;
    cancelRuntimeAdmission();
    pendingSession = 0;
    return -1;
  }
  studio_link::Reply reply;
  if (!studio_link::answer(reply)) return 0;
  const auto action = pendingSession;
  pendingSession = 0;
  if (reply.status != 200) return reply.status ? reply.status : -1;
  if (action >= ARC_INSTANCE_PREPARE) {
    ArcInstanceResult r{};
    memcpy(&r, &reply.result, sizeof r);
    if (!r.id) return -1;
    if (action != ARC_INSTANCE_PREPARE && !match.hasAdmission(reply.ticket)) {
      runtimeStart = hal::millis();
      if (!runtimeCandidate.open(nullptr, reply.ticket, runtimeStart, 0, &studio_link::kWire)) return -1;
      runtimeConnecting = true;
      runtimeAdmission = r;
      pendingSession = action;
      return 0;
    }
    memcpy(msg.data, &r, sizeof r);
    return 200;
  }
  if (reply.ticket[0] && !match.open(nullptr, reply.ticket, hal::millis(), 0, &studio_link::kWire)) return -1;
  if (action == ARC_SESSION_LEAVE || action == ARC_ROOM_LEAVE) match.finish();
  memcpy(msg.data, &reply.result, sizeof reply.result);
  return 200;
}

int sessionControl(int op, ArcLocal &msg) {
  if (!manifest || localActive) return -1;
  if (studio_link::active()) return loader::lists(*manifest, ARC_IF_ONLINE) ? localSession(op, msg) : -1;
  if (op == ARC_OP_SESSION_BEGIN) {
    ArcSessionRequest r{};
    memcpy(&r,msg.data,sizeof r);
    if (pendingSession || !arcSessionActionKnown(r.action) || r.limit>128 || r.mode>2 ||
        r.tag[24] || r.save[24] || r.code[12] || r.nick[20]) return -1;
    const bool runtime = r.action>=ARC_INSTANCE_PREPARE;
    const bool autoQueue = r.action>=ARC_QUEUE_JOIN && !runtime;
    const bool scopedLeave = r.action==ARC_SESSION_LEAVE &&
        (scopedCode[0] || (game_module && game_module->privateTest));
    if(runtime || autoQueue || scopedLeave) {
      // Public and private builds alike use a verified package on this path;
      // stale or missing proof is an error, never a generic Lobby fallback.
      if(!game_module || !game_module->serviceLaunch.active())return -1;
      using A=game_service::Action;
      game_service::Command command;
      if(scopedLeave) {
        if(!scopedCode[0] || strcmp(scopedCode,r.code))return -1;
        command.action=A::Leave;memcpy(command.code,r.code,sizeof r.code);
      } else if(runtime) {
        command.action=r.action==ARC_INSTANCE_PREPARE?A::Prepare:r.action==ARC_INSTANCE_JOIN?A::Join:A::Transfer;
        memcpy(command.code,r.code,sizeof r.code);memcpy(command.text,r.tag,sizeof r.tag);
        memcpy(command.detail,msg.data+sizeof r,sizeof command.detail);
      } else {
        command.action=r.action==ARC_QUEUE_JOIN?A::QueueJoin:r.action==ARC_QUEUE_POLL?A::QueuePoll:A::QueueCancel;
        if(command.action!=A::QueueJoin)memcpy(command.code,msg.data+sizeof r,sizeof command.code);
      }
      if(!network::submitGameService(settings::get().players.active,command))return -1;
      pendingScoped=true;pendingSession=r.action;return 0;
    }
    if (!loader::lists(*manifest, ARC_IF_ONLINE)) return -1;
    static const char *actions[]={"","sessionCreate","sessionFind","sessionJoin","sessionResume",
                                  "sessionStart","sessionInvite","sessionLeave",
                                  nullptr,nullptr,nullptr,nullptr,"gameRPC",
                                  "current","create","quick","join","ready","start","ticket","leave"};
    identity::Request q(identity::Op::Lobby);
    q.action=actions[r.action]; q.game=manifest->id; q.version=manifest->game_version;
    q.code=r.code; q.nick=r.nick; q.text=r.tag; q.detail=r.save; q.cursor=r.cursor;
    q.sessionLimit=r.limit; q.sessionFlags=r.flags;
    q.operation=r.mode==2?"wasm":r.mode==1?"relay":"";
    if (r.action>=ARC_ROOM_CURRENT) {
      q.operation.clear();
      if (r.action==ARC_ROOM_TICKET) q.operation=(game_module && game_module->info.fit.server)?"wasm":"relay";
    } else if (r.action==ARC_GAME_RPC) {
      q.operation.clear();
      q.sessionLimit=1;
      for (unsigned i=0;i<r.limit;i++) {
        const char *hex="0123456789abcdef";
        auto b=msg.data[sizeof r+i];
        q.operation+=hex[b>>4]; q.operation+=hex[b&15];
      }
    }
    if (!network::submitIdentity(settings::get().players.active,q)) return -1;
    pendingSession=r.action;
    return 0;
  }
  if (!pendingSession) return -1;
  if (runtimeConnecting) {
    ArcLocal response{};
    const uint32_t now=hal::millis();
    if (!network::gameSeatValid()) {cancelRuntimeAdmission();pendingSession=0;return -1;}
    runtimeCandidate.poll(ARC_OP_MATCH_POLL,response,now);
    if (response.state==ARC_LOCAL_PLAYING) {
      // Only after authenticated acknowledgment from the destination.
      if (!network::gameSeatValid()) {cancelRuntimeAdmission();pendingSession=0;return -1;}
      match.take(runtimeCandidate);
      memcpy(scopedCode,runtimeAdmission.code,sizeof scopedCode);
      runtimeConnecting=false;
      pendingSession=0;
      memcpy(msg.data,&runtimeAdmission,sizeof runtimeAdmission);
      return 200;
    }
    if (response.state==ARC_LOCAL_LOST||now-runtimeStart>=3500) {
      cancelRuntimeAdmission();
      if(!scopedCode[0]) network::endGameSeat();
      pendingSession=0;
      return -1;
    }
    return 0;
  }
  identity::Reply reply;
  uint16_t port=8788;
  if(pendingScoped) {
    game_service::Answer got;
    if(!network::takeGameService(got))return 0;
    pendingScoped=false;
    reply.status=got.status;reply.code=got.code;reply.operation=got.state;reply.next=got.instance;
    reply.value=got.queue;reply.ticket=got.ticket;reply.matchHost=got.host;port=got.port;
  } else if (!network::takeIdentity(reply)) return 0;
  auto action=pendingSession;
  pendingSession=0;
  if (reply.status!=200) return reply.status ? reply.status : -1;
  if (action>=ARC_INSTANCE_PREPARE) {
    ArcInstanceResult r{};
    r.id=reply.next;
    if (!r.id) return -1;
    if (action==ARC_INSTANCE_PREPARE) {
      memcpy(msg.data,&r,sizeof r);
      return 200;
    }
    if (reply.code.size()!=12) return -1;
    snprintf(r.code,sizeof r.code,"%s",reply.code.c_str());
    const std::string url=ARCLET_NETWORK_URL;
    const auto host=reply.matchHost.empty()?url.substr(8,url.find_first_of(":/",8)-8):reply.matchHost;
    if (!network::gameSeatValid())return -1;
    if (match.hasAdmission(reply.ticket.c_str())) {
      memcpy(scopedCode,r.code,sizeof scopedCode);
      memcpy(msg.data,&r,sizeof r);
      return 200;
    }
    runtimeStart=hal::millis();
    if (!runtimeCandidate.open(host.c_str(),reply.ticket.c_str(),runtimeStart,port)) {
      if(!scopedCode[0]) network::endGameSeat();
      return -1;
    }
    runtimeConnecting=true;
    runtimeAdmission=r;
    pendingSession=action;
    return 0;
  }
  if (action>=ARC_QUEUE_JOIN) {
    ArcQueueResult q{};
    const char *states[] = {"","waiting","assigned","cancelled","disabled","expired","ended"};
    for (unsigned i=1;i<sizeof(states)/sizeof(*states);i++) {
      if (reply.operation == states[i]) { q.state=i; break; }
    }
    if (!q.state) return -1;
    if (q.state==ARC_QUEUE_ASSIGNED && action!=ARC_QUEUE_CANCEL) {
      if(!network::gameSeatValid() || !match.open(reply.matchHost.c_str(),reply.ticket.c_str(),hal::millis(),port)){
        network::endGameSeat();return -1;
      }
      snprintf(scopedCode,sizeof scopedCode,"%s",reply.code.c_str());
    }
    snprintf(q.code,sizeof q.code,"%s",reply.code.c_str());
    snprintf(q.ticket,sizeof q.ticket,"%s",reply.value.c_str());
    memcpy(msg.data,&q,sizeof q);
    return 200;
  }
  if (action==ARC_SESSION_CREATE || action==ARC_SESSION_JOIN || action==ARC_SESSION_RESUME ||
      action==ARC_ROOM_TICKET) {
    if (!connectMatch(reply.ticket.c_str(),reply.matchHost)) return -1;
    scopedCode[0]=0;network::endGameSeat();
  }
  if (action==ARC_SESSION_LEAVE || action==ARC_ROOM_LEAVE) {match.finish();scopedCode[0]=0;network::endGameSeat();}
  ArcSessionResult result{};
  result.next=reply.next; result.canCreate=reply.canCreate;
  snprintf(result.code,sizeof result.code,"%s",reply.code.c_str());
  if (action>=ARC_ROOM_CURRENT && action<=ARC_ROOM_LEAVE) {
    result.next=(reply.host?ARC_ROOM_HOST:0)|(reply.started?ARC_ROOM_STARTED:0);
  }
  if (action==ARC_GAME_RPC) {
    if (reply.value.size()>256 || reply.value.size()%2) return -1;
    auto bytes=reinterpret_cast<unsigned char *>(result.entries);
    for (unsigned i=0;i<reply.value.size();i++) {
      char c=reply.value[i];
      if (!(c>='0' && c<='9') && !(c>='a' && c<='f')) return -1;
      bytes[i/2]=(bytes[i/2]<<4)|(c<='9'?c-'0':c-'a'+10);
    }
    result.count=reply.value.size()/2;
  } else for (auto &row:reply.items) {
    if (result.count==4) break;
    auto &e=result.entries[result.count++];
    if (action>=ARC_ROOM_CURRENT) {
      snprintf(e.tag,sizeof e.tag,"%.20s",row.nick.c_str());
      e.count=row.state=="ready";
      continue;
    }
    snprintf(e.code,sizeof e.code,"%s",row.text.c_str());
    snprintf(e.tag,sizeof e.tag,"%s",row.status.c_str());
    e.count=row.online; e.limit=row.id; e.mode=row.state=="wasm"?2:1;
  }
  memcpy(msg.data,&result,sizeof result);
  return 200;
}

int32_t pLocal(int32_t op, uint32_t arg, ArcLocal *info) {
  if (op >= ARC_OP_DATABASE_BEGIN && op <= ARC_OP_FILES_CANCEL && studio_link::active())
    return studio_link::databaseCall(op, arg, *info);
  if (op >= ARC_OP_DATABASE_BEGIN && op <= ARC_OP_FILES_CANCEL)
    return network::databaseCall(op,arg,info);
  if (op == ARC_OP_SESSION_BEGIN || op == ARC_OP_SESSION_RESULT) return sessionControl(op,*info);
  if (op == ARC_OP_MATCH_POLL || op == ARC_OP_MATCH_SEND) {
    if (game_module && game_module->privateTest && !scopedCode[0]) return -1;
    if (scopedCode[0] && !network::gameSeatValid()) return -1;
    const auto rc=match.poll(op,*info,hal::millis());
    if(scopedCode[0] && op==ARC_OP_MATCH_POLL && info->state==ARC_LOCAL_LOST) network::endGameSeat();
    return rc;
  }
  if (match.active()) return -1;
  if (!manifest || !loader::lists(*manifest, ARC_IF_LOCAL)) return -1;
  if (op == ARC_OP_LOCAL_LEAVE) {
    if (localActive) requestRadio(Radio::Stop);
    *info = {};
    return 0;
  }
  if (op == ARC_OP_LOCAL_HOST || op == ARC_OP_LOCAL_SCAN) {
    if (!localActive) requestRadio(Radio::Start);
    if (!localActive) return -1;
    session.close();
    session.open({hal::net::localSend, hal::net::localReceive}, local::gameKey(manifest->id, arg),
                 hal::random32(), op == ARC_OP_LOCAL_HOST, hal::millis());
  }
  return session.step(op, arg, *info, hal::millis());
}

int pLanguage() { return settings::get().language; }
int pBattery() { return hal::batteryPercent(); }
const ArcCaps *pCaps() { return &caps::current(); }

}  // namespace

bool connectMatch(const char *ticket, const std::string &host) {
  if (!host.empty()) return match.open(host.c_str(), ticket, hal::millis());
  std::string url = ARCLET_NETWORK_URL;
  return match.open(url.substr(8, url.find_first_of(":/", 8) - 8).c_str(), ticket, hal::millis());
}
void closeMatch() {
  cancelRuntimeAdmission();
  match.finish();
}

void bindEngine() {
  static bool bound = false;
  if (bound) return;
  engine::Platform p = {};
  p.version = network::version();
  {
    const auto c = caps::console();
    p.panel = c.panel;
    p.panel_w = c.width;
    p.panel_h = c.height;
  }
  p.millis = pMillis;
  p.micros = pMicros;
  p.delay_ms = diagnostics::gameDelay;
  p.random32 = hal::random32;
  p.log = pLog;
  p.buttons = pButtons;
  p.input_info = pInputInfo;
  p.stick = pStick;
#if ARCLET_TOUCH
  if (board().touch) p.pointer = [](int16_t *x, int16_t *y) { return board().touch->read(x, y); };
#endif
  p.present_mono = pPresentMono;
  p.present_frame = pPresentFrame;
  p.named_save_read = gameCall<saves::readNamed>;
  p.named_save_list = gameCall<saves::listNamed>;
  p.named_save_delete = gameCall<saves::deleteNamed>;
  p.named_save_begin = gameCall<saves::beginNamed>;
  p.named_save_append = gameCall<saves::appendNamed>;
  p.named_save_finish = gameCall<saves::finishNamed>;
  p.language = pLanguage;
  p.battery = pBattery;
  p.rumble = nullptr;
  p.caps = pCaps;
  p.net_status = gameCall<online::status>;
  p.time_unix = gameCall<online::timeUnix>;
  p.http_get = gameCall<online::httpGet>;
  p.content_save = gameCall<online::contentSave>;
  p.content_load = gameCall<online::contentLoad>;
  p.content_size = gameCall<online::contentSize>;
  p.content_erase = gameCall<online::contentErase>;
  p.service = gameCall<pLocal>;
  p.achievement = gameCall<saves::achievement>;
  p.system_app = gameCall<sysapp::api>;
  p.wait_frame = [] {
    CriticalGameCall guard;
    if (auto *display = board().display) display->waitFrame();
  };
  p.memory_active = [] { return game_memory.active(); };
  p.memory_alloc = allocate;
  p.memory_resize = resize;
  p.memory_free = release;
  p.memory_stats = memoryStats;
  p.resource_size = [] { return game_module ? game_module->info.flash.resource_size : 0; };
  p.resource_map = [] { return game_module ? game_module->resource_bytes : nullptr; };
  p.resource_read = [](uint32_t offset, void *buf, uint32_t size) -> int32_t {
    CriticalGameCall guard;
    return game_module ? loader::readResource(*game_module, offset, buf, size) : -1;
  };
  p.critical_game_call = criticalGameCall;
  engine::bind(p);
  bound = true;
}

void *allocate(size_t bytes, int prefer_external) {
  return allocateTagged(bytes, prefer_external, engine::GameMemory::Kind::Other);
}

void *allocateTagged(size_t bytes, bool prefer_external, engine::GameMemory::Kind kind) {
  CriticalGameCall guard;
  return game_memory.allocate(bytes, prefer_external, kind);
}

void *allocateExternal(size_t bytes, engine::GameMemory::Kind kind) {
  CriticalGameCall guard;
  return game_memory.allocateExternal(bytes, kind);
}

void *resize(void *ptr, size_t bytes, int prefer_external) {
  return resizeTagged(ptr, bytes, prefer_external, engine::GameMemory::Kind::Other);
}

void *resizeTagged(void *ptr, size_t bytes, bool prefer_external, engine::GameMemory::Kind kind) {
  CriticalGameCall guard;
  return game_memory.resize(ptr, bytes, prefer_external, kind);
}

void release(void *ptr) {
  CriticalGameCall guard;
  game_memory.release(ptr);
}

void memoryStats(ArcMemoryStats *stats) {
  CriticalGameCall guard;
  *stats = game_memory.stats();
}

namespace {
struct RunCtx {
  const loader::Module *m;
  int result;
  hal::Sem *done;
  LaunchStatus::Error error = LaunchStatus::Ok;
  uint32_t entry_ms = 0;
  std::atomic<bool> entered{false};
};

bool stopGameTask(hal::Task *task) {
  if (critical_calls.load()) return false;
  struct Stop {
    hal::Task *task;
    bool stopped = false;
  } stop{task};
  return hal::taskCallOnGameCore([](void *arg) {
    auto &request = *static_cast<Stop *>(arg);
    if (critical_calls.load()) return;
    hal::taskSuspend(request.task);
    request.stopped = true;
  }, &stop) && stop.stopped;
}

void gameTask(void *arg) {
  auto *ctx = static_cast<RunCtx *>(arg);
  const auto &manifest = ctx->m->info.manifest;
  {
    CriticalGameCall guard;
    game_memory.begin({
        [](size_t n, bool external) { return external ? hal::allocExternal(n) : hal::allocData(n); },
        hal::freeMem, memorySpace}, kSystemMemoryReserve);
    const auto memory = game_memory.stats();
    const uint64_t grant = uint64_t(memory.internal.available) + memory.external.available;
    hal::log("[memory] launch internal=%u largest=%u external=%u largest=%u min=%u wanted=%u\n",
             unsigned(memory.internal.limit), unsigned(memory.internal.largest),
             unsigned(memory.external.limit), unsigned(memory.external.largest),
             unsigned(manifest.ram_min), unsigned(manifest.ram_wanted));
    if (grant < manifest.ram_min) ctx->error = LaunchStatus::HeapBudget;
  }
  // Verify again after loading/allocating; an expired test never enters game_main.
  if (ctx->error == LaunchStatus::Ok &&
      !(ctx->m->privateTest && ctx->m->testExpired(hal::micros64()))) {
    ctx->entry_ms = hal::millis();
    ctx->entered.store(true,std::memory_order_release);
    ctx->result = ctx->m->entry(&engine::host());
  }
  hal::semGive(ctx->done);
  hal::taskSuspendSelf();  // the runner deletes this task; never return from an RTOS task
}
constexpr uint32_t kGraceMs = 500;  // time a game gets to return by itself after HOME

// One run at a time: the kernel fills this in, gives `start` and waits for `ended`.
struct Watch {
  hal::Sem *start = nullptr, *ended = nullptr;
  RunCtx *ctx = nullptr;
  hal::Task *task = nullptr;
  bool ready = false, stopped = false;
} watch;

// Returns once the game task is suspended for good.
void watchGame() {
  RunCtx &ctx = *watch.ctx;
  const loader::Module &m = *ctx.m;
  uint32_t exit_since = 0;
  bool finished = false;
  for (;;) {
    finished = finished || hal::semTake(ctx.done, 20);
    if (finished) {
      // The game can still be between signaling completion and suspending itself.
      if (stopGameTask(watch.task)) return;
      hal::delayMs(1);
      continue;
    }
    // Bound a test that is already running, even if the radio is off. Use
    // normal HOME teardown, giving saves the same short grace period.
    const bool expired = m.privateTest && m.testExpired(hal::micros64());
    if (!engine::exitRequested() && (input::homeRequested() || expired)) {
#ifdef ARCLET_STUDIO_QEMU
      homeStart = hal::micros();
      hal::runtimeMemory("HOME");
#endif
      engine::requestExit();  // ask nicely first: should_exit() turns true, EXIT event
      exit_since = hal::millis();
    }
    if (engine::exitRequested() && !exit_since) exit_since = hal::millis();  // exit_to_launcher()
    if (exit_since && hal::millis() - exit_since > kGraceMs && stopGameTask(watch.task)) {
      if (hal::semTake(ctx.done, 0)) return;  // returned while the stop was being sent
      watch.stopped = true;
      return;
    }
  }
}

void watchdogTask(void *) {
  // The game-core stop callback inherits this priority so it can preempt a
  // busy game. On single-core builds the watchdog preempts it directly.
  for (;;) {
    if (!hal::semTake(watch.start, hal::kForever)) continue;
    watchGame();
    hal::semGive(watch.ended);
  }
}
}  // namespace

bool beginWatchdog() {
  watch.start = hal::semBinary(false);
  watch.ended = hal::semBinary(false);
  watch.ready = watch.start && watch.ended &&
                hal::taskSpawn("watchdog", watchdogTask, nullptr, 3072, hal::kPrioGame + 1, hal::kCoreSystem);
  return watch.ready;
}

int run(const loader::Module &m, uint32_t stack_bytes, int no_task_memory, LaunchStatus *status,
        void (*background)()) {
  hal::profileLoopHeap("prepare_game_image");

  RunCtx ctx{&m, -1, watch.ready ? hal::semBinary(false) : nullptr};
  if (!ctx.done) {
    if (status) status->error = LaunchStatus::TaskMemory;
    return no_task_memory;
  }
  bindEngine();
  engine::beginGame();
  g_paused_ms = 0;
  g_playHeld.store(false,std::memory_order_relaxed);
  g_pad_in_game = false;
  input::clearHome();
  const std::string library_id = m.developer ? devmode::libraryId(m.name) : m.name;
  saves::open(library_id.c_str(), m.privateTest || m.transientSaves);
  if(m.privateTest) { closeMatch(); scopedCode[0]=0; }
  manifest = m.info.manifest.kind == ARC_KIND_SYSTEM ? nullptr : &m.info.manifest;
  online::beginGame(m.info.manifest);
  hal::crashSet(library_id.c_str());
  // Next to a busy game on its own core, this task still gets its turn.
  const int old_prio = hal::taskSelfPriority();
  hal::taskSetSelfPriority(hal::kPrioGame);
  hal::profileLoopHeap("runner_saves_engine");
  game_module = &m;
  hal::Task *task = hal::taskSpawn("game", gameTask, &ctx, stack_bytes, hal::kPrioGame, hal::kCoreGame);
  hal::profileLoopHeap("create_game_task");

  bool observedEntry = false, leaving = false;
  if (task) {
    watch.ctx = &ctx;
    watch.task = task;
    watch.stopped = false;
    hal::semGive(watch.start);
  } else {
    ctx.error = LaunchStatus::TaskMemory;
  }
  // The watchdog ends the run. Everything else that goes on next to a module happens here.
  static hal::Task *profiled;
  profiled = task;
  if (task) diagnostics::watchGame([] {
    const auto memory = game_memory.stats();
    return diagnostics::GameUse{hal::taskStackFree(profiled), uint32_t(memory.internal.used + memory.external.used),
                                uint32_t(memory.internal.peak + memory.external.peak),
                                uint32_t(memory.internal.limit + memory.external.limit)};
  });
  while (task) {
    const bool ended = hal::semTake(watch.ended, studio_link::active() ? 5 : 20);
    if (observedEntry || ctx.entered.load(std::memory_order_acquire)) {
      if (!observedEntry) playtime::tick(ctx.entry_ms,false);
      observedEntry = true;
      playtime::tick(hal::millis(),g_playHeld.load(std::memory_order_relaxed));
    }
    if (ended) break;
    switchRadio();
    if (background && !engine::exitRequested() && !input::homeRequested()) background();

    // Dev aid on the serial console: q = HOME, U D L R A B = press that button for 150 ms.
    diagnostics::pollProfile();
    for (int c; (c = hal::consoleCommand()) >= 0;) {
      if (c == 'W') {
        studio_link::receive();
        continue;
      }
      if (diagnostics::command(c)) continue;
      if (c == 'q') input::requestHome();
      input::consoleKey(c);
    }
    studio_link::pump();
    if (!leaving && engine::exitRequested()) {
      leaving = true;
      network::revokeGameServices();
    }
  }
  diagnostics::watchGame(nullptr);
  if (task && watch.stopped) {
    const uint32_t pc = hal::taskPc(task), text = m.textAddress();
    if (pc >= text && pc < text + m.text_size)
      hal::log("[runner] game did not exit in time, stopped at text+%x\n", unsigned(pc - text));
    else
      hal::log("[runner] game did not exit in time, stopped in system code at %08x\n", unsigned(pc));
    ctx.result = -1;
    if (status) status->stopped = true;
  }
  const uint32_t stack_free = task ? hal::taskStackFree(task) : 0;
  if (task) hal::taskDelete(task);  // the game is suspended and can no longer submit a frame
  game_module = nullptr;
  radio.store(Radio::Idle);
  leaveLocal();
  if (runtimeConnecting) {
    // The HTTP result was already consumed. HOME during UDP admission must
    // close only the tentative socket, not wait for a nonexistent reply.
    cancelRuntimeAdmission();
    pendingSession=0;
  }
  network::revokeGameServices();
  if(pendingScoped){pendingScoped=false;pendingSession=0;}
  if(scopedCode[0]) {match.finish();scopedCode[0]=0;}
  if (studio_link::active()) {
    match.finish();
    pendingSession = 0;
  }
  if (pendingSession) {
    identity::Reply unused;
    while (!network::takeIdentity(unused)) hal::delayMs(5);
    pendingSession=0;
  }
  manifest = nullptr;
  online::endGame();
  engine::endGame();  // stops sound (sequences may point into the game) and frees the canvas
  if (game_memory.active()) {
    const auto memory = game_memory.stats();
    using Kind = engine::GameMemory::Kind;
    const auto heap = game_memory.usage(Kind::JavaHeap);
    const auto native = game_memory.usage(Kind::JavaNative);
    const auto decode = game_memory.usage(Kind::JavaDecode);
    if (heap.peak || native.peak || decode.peak)
      hal::log("[java] memory_bytes heap_peak=%u native_peak=%u decode_peak=%u decode_live=%u\n",
               unsigned(heap.peak), unsigned(native.peak), unsigned(decode.peak), unsigned(decode.used));
    game_memory.end();
    hal::log("[memory] peak internal=%u external=%u reclaimed=%u stack_free=%u failed_size=%u failure=%d\n",
             unsigned(memory.internal.peak), unsigned(memory.external.peak),
             unsigned(memory.internal.used + memory.external.used), unsigned(stack_free),
             unsigned(memory.failed_size), memory.failure);
  }
  hal::crashClear();
  saves::close();  // a stopped game keeps everything it stored before HOME
  if (status) status->error = ctx.error;
  const int result = ctx.error == LaunchStatus::Ok ? ctx.result : no_task_memory;
  hal::semDelete(ctx.done);
  input::clearHome();
  hal::taskSetSelfPriority(old_prio);
  hal::delayMs(1);  // let the idle task reclaim the game task's stack
  return result;
}

}  // namespace arclet::runner
