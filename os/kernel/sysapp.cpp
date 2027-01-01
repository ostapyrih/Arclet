#include "kernel/sysapp.h"

#include <string.h>

#include <algorithm>
#include <memory>

#include "engine/api.h"
#include "kernel/app_bridge.h"
#include "launcher/launcher.h"
#include "system/ui_api.h"

namespace arclet::sysapp {

namespace {
launcher::LauncherHost *g_host = nullptr;
bool g_active = false;
std::string g_launch;
std::string g_argument, g_next_argument;  // of launch_with: this app's, and the next one's
uint32_t (*g_taps)() = nullptr;

uint32_t taps() { return (g_taps ? g_taps() : engine::sys().input->pressed()) & ARC_BTN_CORE; }

AppBridge &bridge(bool one_task = false) {
  static AppBridge b([&] {
    AppBridge::Env env;
    env.millis = [] { return engine::sys().core->millis(); };
    env.pause = [] { engine::sys().core->delay_ms(4); };
    env.closing = [] { return engine::exitRequested(); };
    if (one_task) env.inline_service = true, env.refresh_ms = 0;
    return env;
  }());
  return b;
}

void request(Op op, const char *text = "", uint32_t number = 0) {
  engine::CriticalGameCall guard;
  if (!bridge().post(op, text ? text : "", "", number))
    engine::sys().core->log("[app] a request was refused: no permission, or the app is closing\n");
}

// The snapshot the pointers in ArcStoreStatus / ArcStoreGame point into: the app's own
// hold on it, replaced by store_status() and store_detail_status().
AppBridge::Store g_store;
std::shared_ptr<const launcher::StoreGame> g_detail;

void storeStatus(ArcStoreStatus *out) {
  engine::CriticalGameCall guard;
  g_store = bridge().store();
  const auto &info = g_store.info;
  *out = ArcStoreStatus{};
  out->state = uint8_t(info.state);
  out->cached = info.cached;
  out->online = g_store.online;
  out->job = uint8_t(info.job);
  out->progress = info.progress;
  out->count = g_store.games ? uint32_t(g_store.games->size()) : 0;
  out->date = info.date.c_str();
  out->error = info.error.c_str();
  out->job_id = info.job_id.c_str();
  out->job_error = info.job_error.c_str();
  out->drivers = g_store.drivers ? uint32_t(g_store.drivers->size()) : 0;
}

int storeRow(const launcher::StoreGame &g, ArcStoreGame *out) {
  *out = ArcStoreGame{};
  out->id = g.id.c_str();
  out->title = g.title.c_str();
  out->author = g.author.c_str();
  out->genre = g.genre.c_str();
  out->description = g.description.c_str();
  out->license = g.license.c_str();
  out->icon_base64 = g.icon_base64.c_str();
  out->version = g.version.c_str();
  out->missing = g.missing.c_str();
  out->version_num = g.version_num;
  out->size = g.size;
  out->state = uint8_t(g.state);
  return 1;
}

int storeGame(uint32_t i, ArcStoreGame *out) {
  return g_store.games && i < g_store.games->size() ? storeRow((*g_store.games)[i], out) : 0;
}
int storeDriver(uint32_t i, ArcStoreGame *out) {
  return g_store.drivers && i < g_store.drivers->size() ? storeRow((*g_store.drivers)[i], out) : 0;
}
void storePage(uint32_t page) {
  if (!page) {
    engine::CriticalGameCall guard;
    g_store = {};
    g_detail.reset();
  }
  request(Op::StorePage, "", page);
}
void storePageInfo(uint32_t *page, uint32_t *pages) {
  *page = g_store.info.page;
  *pages = g_store.info.pages;
}
void storeDetail(const char *id) { request(Op::StoreDetail, id); }
int storeDetailStatus(ArcStoreGame *out) {
  engine::CriticalGameCall guard;
  auto store = bridge().store();
  if (store.detail_status != 1) return store.detail_status;
  g_detail = std::move(store.detail);
  return storeRow(*g_detail, out);
}
void storeRefresh() {
  storePage(0);
  storePage(1);
}
void storeInstall(const char *id) { request(Op::StoreInstall, id); }
int gamesStoragePolicy() {
  engine::CriticalGameCall guard;
  return bridge().gamePolicy();
}
int setGamesStoragePolicy(uint32_t policy) {
  engine::CriticalGameCall guard;
  return bridge().call(Op::SetGamePolicy, policy);
}
uint32_t storeGameTargets(const char *id) {
  if (!id) return 0;
  engine::CriticalGameCall guard;
  return uint32_t(bridge().call(Op::StoreGameTargets, 0, false, id));
}
int storeInstallTo(const char *id, uint32_t target) {
  if (!id) return 0;
  engine::CriticalGameCall guard;
  return bridge().call(Op::StoreInstallTo, target, false, id);
}

// ---- the console itself. Each g_* below keeps the strings of its last status alive.
template <class T> T *held(std::shared_ptr<T> &keep, std::shared_ptr<T> next) {
  keep = std::move(next);
  return keep.get();
}
std::shared_ptr<const AppBridge::Info> g_info;
std::shared_ptr<const AppBridge::Name> g_name;
std::shared_ptr<const launcher::NetInfo> g_net;
std::shared_ptr<const launcher::PadInfo> g_pad;
std::shared_ptr<const launcher::UpdateInfo> g_update;
std::shared_ptr<const AppBridge::Files> g_files;

void settingsStatus(ArcSettings *out) {
  engine::CriticalGameCall guard;
  const auto p = bridge().prefs();
  *out = ArcSettings{uint8_t(p->language), uint8_t(p->volume), uint8_t(p->brightness), uint8_t(p->theme),
                     uint8_t(p->themes), 0, uint16_t(p->zone), p->theme_name};
}
void setSetting(uint32_t which, int value) {
  static const Op ops[] = {Op::SetLanguage, Op::SetVolume, Op::SetBrightness, Op::SetTheme, Op::SetZone};
  if (which < sizeof ops / sizeof ops[0]) request(ops[which], "", uint32_t(value));
}
void systemInfo(ArcSystemInfo *out) {
  engine::CriticalGameCall guard;
  const auto &i = *held(g_info, bridge().info());
  const auto &s = i.system;
  *out = ArcSystemInfo{};
  out->version = s.version.c_str(), out->board = s.board.c_str(), out->chip = s.chip.c_str();
  out->name = i.name.c_str();
  out->flash_used = s.storage_used, out->flash_total = s.storage_total;
  out->card_used = s.card_used, out->card_total = s.card_total;
  out->ram_free = s.ram_free, out->psram_free = s.psram_free, out->psram_total = s.psram_total;
  out->storage_pending = s.storage_pending;
  out->can_format = i.can_format;
  out->on_card = i.on_card;
}
void consoleName(ArcConsoleName *out) {
  engine::CriticalGameCall guard;
  const auto &n = *held(g_name, bridge().name());
  *out = ArcConsoleName{n.state, n.linked, n.owner, 0, n.status, n.name.c_str()};
}
void consoleNameRequest(const char *name) { request(name ? Op::NameChange : Op::NameAsk, name); }

void netStatus(ArcNetStatus *out) {
  engine::CriticalGameCall guard;
  const auto &n = *held(g_net, bridge().net());
  *out = ArcNetStatus{uint8_t(n.state), n.saved, n.scanning, 0, uint32_t(n.networks.size()), n.ssid.c_str(), n.ip.c_str()};
}
int netNetwork(uint32_t i, ArcNetwork *out) {
  if (!g_net || i >= g_net->networks.size()) return 0;
  const auto &w = g_net->networks[i];
  *out = ArcNetwork{w.ssid.c_str(), int16_t(w.rssi), w.open, 0};
  return 1;
}
void netScan() { request(Op::WifiScan); }
void netJoin(const char *ssid, const char *password) {
  engine::CriticalGameCall guard;
  std::string secret = password ? password : "";
  bridge().post(Op::WifiJoin, ssid ? ssid : "", secret);
  std::fill(secret.begin(), secret.end(), '\0');
}
void netForget() { request(Op::WifiForget); }

void padStatus(ArcPadStatus *out) {
  engine::CriticalGameCall guard;
  const auto &p = *held(g_pad, bridge().pad());
  *out = ArcPadStatus{p.supported, p.pairing, p.connecting, p.connected, p.paired, {}, p.name.c_str()};
}
void padCommand(uint32_t command) {
  static const Op ops[] = {Op::PadPair, Op::PadCancel, Op::PadForget};
  if (command < sizeof ops / sizeof ops[0]) request(ops[command]);
}

void updateStatus(ArcUpdateStatus *out) {
  engine::CriticalGameCall guard;
  const auto &u = *held(g_update, bridge().update());
  *out = ArcUpdateStatus{uint8_t(u.state), uint8_t(u.progress), {}, u.current.c_str(), u.version.c_str(),
                         u.changes.c_str(), u.error.c_str()};
}
void updateCheck() { request(Op::UpdateCheck); }
void updateInstall() { request(Op::UpdateInstall); }

int call(Op op, uint32_t number = 0, bool flag = false) {
  engine::CriticalGameCall guard;
  return bridge().call(op, number, flag);
}
void storageMeasure() { request(Op::StorageMeasure); }
uint32_t storageList(uint32_t kind) {
  const bool ok = call(Op::FileList, kind);
  engine::CriticalGameCall guard;
  g_files = ok ? bridge().files() : nullptr;
  return g_files ? uint32_t(g_files->size()) : 0;
}
int storageFile(uint32_t i, ArcFile *out) {
  if (!g_files || i >= g_files->size()) return 0;
  const auto &f = (*g_files)[i];
  *out = ArcFile{f.title.c_str(), f.size, f.card, {}};
  return 1;
}
int storageMove(uint32_t i) { return call(Op::FileMove, i); }
int storageDelete(uint32_t i) { return call(Op::FileDelete, i); }
int storageDefault(uint32_t kind, int card) { return call(Op::DefaultCard, kind, card != 0); }
int storageFormat() { return call(Op::CardFormat); }
int factoryReset() { return call(Op::FactoryReset); }
int devMode(ArcDevMode *out) {
  engine::CriticalGameCall guard;
  *out = ArcDevMode{};
  if (!bridge().allowed(ARC_PERM_RESET)) return 0;
  const auto &d = held(g_info, bridge().info())->dev;
  *out = ArcDevMode{d.on, d.fixed, uint16_t(d.games), uint16_t(d.drivers), d.bytes};
  return 1;
}
int devModeSet(int on) { return call(Op::DevMode, 0, on != 0); }

void launchAfter(const char *id) {
  if (!bridge().allowed(ARC_PERM_LAUNCH)) return;
  engine::CriticalGameCall guard;
  g_launch = id ? id : "";
  g_next_argument.clear();
}

void launchWith(const char *id, const char *argument) {
  launchAfter(id);
  engine::CriticalGameCall guard;
  g_next_argument = bridge().allowed(ARC_PERM_LAUNCH) && argument ? argument : "";
}
const char *launchArgument() { return g_argument.c_str(); }

int callText(Op op, const char *text) {
  engine::CriticalGameCall guard;
  return bridge().call(op, 0, false, text ? text : "");
}

// ---- the library
std::shared_ptr<const AppBridge::Games> g_games;

uint32_t games(uint32_t *revision) {
  engine::CriticalGameCall guard;
  const auto library = bridge().library();
  if (revision) *revision = library->revision;
  return library->count;
}
uint32_t gamesLoad(uint32_t first) {
  const bool ok = call(Op::GamesLoad, first);
  engine::CriticalGameCall guard;
  g_games = ok ? bridge().games() : nullptr;
  return g_games ? uint32_t(g_games->list.size()) : 0;
}
int game(uint32_t i, ArcGame *out) {
  if (!g_games || i < g_games->first || i - g_games->first >= g_games->list.size()) return 0;
  const auto &g = g_games->list[i - g_games->first];
  *out = ArcGame{g.entry.id.c_str(), g.entry.title.c_str(), g.entry.author.c_str(), g.entry.missing.c_str(),
                 g.icon.empty() ? nullptr : g.icon.data(), g.entry.version, g.entry.size, g.entry.save_bytes};
  return 1;
}
uint32_t gameRuntime(uint32_t i) {
  if (!g_games || i < g_games->first || i - g_games->first >= g_games->list.size()) return ARC_GAME_RUNTIME_NATIVE;
  return g_games->list[i - g_games->first].entry.runtime;
}
int gameDelete(const char *id) { return callText(Op::GameDelete, id); }
int gameEraseSaves(const char *id) { return callText(Op::GameErase, id); }

// ---- players
std::shared_ptr<const AppBridge::Players> g_players;
std::shared_ptr<const AppBridge::Awards> g_awards;

void players(ArcPlayers *out) {
  engine::CriticalGameCall guard;
  const auto &p = *held(g_players, bridge().players());
  *out = ArcPlayers{uint8_t(p.profiles.count), uint8_t(p.profiles.active), p.linked, p.attached, {}};
  for (uint32_t i = 0; i < ARC_PLAYERS_MAX; ++i) out->names[i] = p.profiles.names[i].c_str();
}
int playerSelect(uint32_t slot) { return call(Op::PlayerSelect, slot); }
int playerAdd(const char *name) { return callText(Op::PlayerAdd, name); }
int playerRename(const char *name) { return callText(Op::PlayerRename, name); }
int playerCanErase() { return call(Op::PlayerCanErase); }
int playerErase() { return call(Op::PlayerErase); }
uint32_t awardsLoad() {
  const bool ok = call(Op::AwardsLoad);
  engine::CriticalGameCall guard;
  g_awards = ok ? bridge().awards() : nullptr;
  return g_awards ? uint32_t(g_awards->size()) : 0;
}
int award(uint32_t i, ArcAward *out) {
  if (!g_awards || i >= g_awards->size()) return 0;
  const auto &a = (*g_awards)[i];
  *out = ArcAward{a.game.c_str(), a.title.c_str(), a.progress, a.goal};
  return 1;
}
static_assert(ARC_PLAYERS_MAX == Profiles::limit && ARC_PLAYER_NAME_MAX == Profiles::nameLimit);

// ---- Arclet ID
std::shared_ptr<const AppBridge::Answer> g_answer;

int idRequest(const ArcIdRequest *r) {
  using Id = identity::Op;
  static const Id ops[] = {Id::Me, Id::Login, Id::Register, Id::Recover, Id::Start, Id::Poll, Id::Finish,
                           Id::Logout, Id::Pending, Id::Accept, Id::Reject, Id::Links, Id::Detach, Id::Social, Id::AwardArt};
  static_assert(sizeof ops / sizeof ops[0] == ARC_ID_COUNT);
  if (!r || r->op >= ARC_ID_COUNT) return 0;
  engine::CriticalGameCall guard;
  auto q = std::make_unique<identity::Request>(ops[r->op]);
  if (r->op == ARC_ID_AWARD_ART) {
    if (!g_awards || r->cursor >= g_awards->size()) return 0;
    const auto &a = (*g_awards)[size_t(r->cursor)];
    q->game = a.game;
    q->code = a.code;
    ArcDisplayInfo panel{};
    engine::sys().display->info(&panel);
    q->operation = panel.panel == ARC_PANEL_COLOR ? "color" : "mono";
    return bridge().ask(std::move(q));
  }
  const auto set = [](std::string &to, const char *from) { if (from) to = from; };
  set(q->nick, r->nick), set(q->password, r->password), set(q->email, r->email), set(q->recovery, r->recovery);
  set(q->action, r->action), set(q->text, r->text);
  q->cursor = r->cursor;
  return bridge().ask(std::move(q));
}
void idAnswer(ArcIdAnswer *out) {
  engine::CriticalGameCall guard;
  g_answer = bridge().answer();
  *out = {};
  out->nick = out->code = out->recovery = out->requester = out->operation = out->game = "";
  if (!g_answer) return;
  const auto &r = g_answer->reply;
  *out = ArcIdAnswer{g_answer->state, g_answer->linked, r.owner, r.job != 0, r.status ? r.status : r.failure, uint32_t(r.items.size()),
                     uint32_t(std::max(r.unread, 0)), r.next, r.nick.c_str(), r.code.c_str(), r.recovery.c_str(),
                     r.requester.c_str(), r.operation.c_str(), r.game.c_str()};
}
int idItem(uint32_t i, ArcIdItem *out) {
  if (!g_answer || i >= g_answer->reply.items.size()) return 0;
  const auto &s = g_answer->reply.items[i];
  *out = ArcIdItem{s.id, uint32_t(std::max(s.unread, 0)), s.nick.c_str(), s.state.c_str(), s.status.c_str(),
                   s.avatar.c_str(), s.game.c_str(), s.text.c_str(), s.at.c_str()};
  return 1;
}

void state(ArcSystemState *out) {
  engine::CriticalGameCall guard;
  *out = bridge().state();
}
void canvas() {
  engine::beginUi();
}

ArcSystemApi g_api;
ArcSystemApi g_java;
}  // namespace

void begin(launcher::LauncherHost &host) { begin(host, false); }
void begin(launcher::LauncherHost &host, bool one_task) {
  g_host = &host;
  bridge(one_task);
}

void open(uint32_t permissions) {
  if (!g_host) return;
  bridge().open(*g_host, permissions);
  g_argument.swap(g_next_argument);
  g_next_argument.clear();
  g_api = ArcSystemApi{};
  g_api.hdr = {ARC_IF_SYSTEM, ARC_SYSTEM_VERSION, sizeof(ArcSystemApi)};
  g_api.store_status = storeStatus;
  g_api.store_game = storeGame;
  g_api.store_refresh = storeRefresh;
  g_api.store_install = storeInstall;
  g_api.launch_after = launchAfter;
  g_api.store_page = storePage;
  g_api.store_page_info = storePageInfo;
  g_api.store_detail = storeDetail;
  g_api.store_detail_status = storeDetailStatus;
  g_api.permissions = permissions;
  g_api.state = state;
  g_api.canvas = canvas;
  g_api.settings = settingsStatus;
  g_api.set_setting = setSetting;
  g_api.system_info = systemInfo;
  g_api.console_name = consoleName;
  g_api.console_name_request = consoleNameRequest;
  g_api.net_status = netStatus;
  g_api.net_network = netNetwork;
  g_api.net_scan = netScan;
  g_api.net_join = netJoin;
  g_api.net_forget = netForget;
  g_api.pad_status = padStatus;
  g_api.pad_command = padCommand;
  g_api.update_status = updateStatus;
  g_api.update_check = updateCheck;
  g_api.update_install = updateInstall;
  g_api.storage_measure = storageMeasure;
  g_api.storage_list = storageList;
  g_api.storage_file = storageFile;
  g_api.storage_move = storageMove;
  g_api.storage_delete = storageDelete;
  g_api.storage_default = storageDefault;
  g_api.storage_format = storageFormat;
  g_api.factory_reset = factoryReset;
  g_api.taps = taps;
  g_api.games = games;
  g_api.games_load = gamesLoad;
  g_api.game = game;
  g_api.game_delete = gameDelete;
  g_api.game_erase_saves = gameEraseSaves;
  g_api.players = players;
  g_api.player_select = playerSelect;
  g_api.player_add = playerAdd;
  g_api.player_rename = playerRename;
  g_api.player_can_erase = playerCanErase;
  g_api.player_erase = playerErase;
  g_api.awards_load = awardsLoad;
  g_api.award = award;
  g_api.id_request = idRequest;
  g_api.id_answer = idAnswer;
  g_api.id_item = idItem;
  g_api.launch_with = launchWith;
  g_api.launch_argument = launchArgument;
  g_api.ui = &arc::ui::firmwareApi();
  g_api.store_driver = storeDriver;
  g_api.game_runtime = gameRuntime;
  g_api.game_storage_policy = gamesStoragePolicy;
  g_api.game_storage_set_policy = setGamesStoragePolicy;
  g_api.store_game_targets = storeGameTargets;
  g_api.store_install_to = storeInstallTo;
  g_api.dev_mode = devMode;
  g_api.dev_mode_set = devModeSet;
  g_active = true;
}

void setTaps(uint32_t (*taps)()) { g_taps = taps; }

void service() {
  if (g_active) bridge().service();
}

void close() {
  if (!g_active) return;
  g_active = false;
  g_store = {};
  g_detail.reset();
  g_info.reset(), g_name.reset(), g_net.reset(), g_pad.reset(), g_update.reset(), g_files.reset();
  g_games.reset(), g_players.reset(), g_awards.reset(), g_answer.reset();
  bridge().close();
}

void setJavaHost(const ArcJavaHost *host) {
  g_java.hdr = {ARC_IF_SYSTEM, ARC_SYSTEM_VERSION, sizeof(g_java)};
  g_java.java_host = host;
}

const ArcInterface *api() {
  if (g_java.java_host) return &g_java.hdr;
  return g_active ? &g_api.hdr : nullptr;
}

std::string takeLaunch() {
  std::string s;
  s.swap(g_launch);
  return s;
}

}  // namespace arclet::sysapp
