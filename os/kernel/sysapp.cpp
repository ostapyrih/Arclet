#include "kernel/sysapp.h"

#include <string.h>

#include <memory>

#include "engine/api.h"
#include "kernel/app_bridge.h"
#include "launcher/launcher.h"

namespace arclet::sysapp {

namespace {
launcher::LauncherHost *g_host = nullptr;
bool g_active = false;
std::string g_launch;

AppBridge &bridge(bool one_task = false) {
  static AppBridge b([&] {
    AppBridge::Env env;
    env.millis = [] { return engine::api().millis(); };
    env.pause = [] { engine::api().delay_ms(4); };
    env.closing = [] { return engine::exitRequested(); };
    if (one_task) env.inline_service = true, env.refresh_ms = 0;
    return env;
  }());
  return b;
}

// The system's widgets while an app runs them: the app's own input, HOME ends a screen,
// everything else goes through the bridge.
class AppHost : public launcher::LauncherHost {
 public:
  uint32_t navigation() override { return engine::api().buttons_pressed() & ARC_BTN_CORE; }
  std::string launchRequest() override { return engine::exitRequested() ? "exit" : ""; }
  int setting(const char *key) override { return strcmp(key, "lang") ? 0 : bridge().state().language; }
  int battery() override { return bridge().state().battery; }
  int clock() override { return bridge().state().clock; }
  launcher::NetInfo::State netState() override { return launcher::NetInfo::State(bridge().state().wifi); }
  launcher::NetInfo net() override { return bridge().net(); }
  void netScan() override { bridge().post(Op::WifiScan); }
  void netJoin(const std::string &ssid, const std::string &pass) override { bridge().post(Op::WifiJoin, ssid, pass); }
  void netForget() override { bridge().post(Op::WifiForget); }

  // Not for apps: the kernel's own screens use the kernel's host.
  int gameCount() override { return 0; }
  launcher::GameEntry game(int) override { return {}; }
  bool deleteGame(const std::string &) override { return false; }
  bool deleteSaves(const std::string &) override { return false; }
  std::string message() override { return ""; }
  void clearMessage() override {}
  void setSetting(const char *, int) override {}
  int themeCount() override { return 0; }
  const char *themeName(int) override { return ""; }
  std::string lastGame() override { return ""; }
  void factoryReset() override {}
  launcher::SystemInfo info() override { return {}; }
} g_app_host;

void request(Op op, const char *text = "", uint32_t number = 0) {
  engine::CriticalGameCall guard;
  if (!bridge().post(op, text ? text : "", "", number))
    engine::api().log("[app] a request was refused: no permission, or the app is closing\n");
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

void launchAfter(const char *id) {
  if (!bridge().allowed(ARC_PERM_LAUNCH)) return;
  engine::CriticalGameCall guard;
  g_launch = id ? id : "";
}

void state(ArcSystemState *out) {
  engine::CriticalGameCall guard;
  *out = bridge().state();
}
void canvas() {
  const ArcCaps *caps = engine::api().caps();
  if (caps->display_class != ARC_DISPLAY_COLOR) engine::api().gfx_begin(ARC_GFX_MONO);
  else engine::beginUi(caps->display_w ? caps->display_w : 160, caps->display_h ? caps->display_h : 120);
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
  g_api = ArcSystemApi{};
  g_api.size = sizeof(ArcSystemApi);
  g_api.ui = launcher::appUi(&engine::api(), g_app_host);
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
  g_active = true;
}

void service() {
  if (g_active) bridge().service();
}

void close() {
  if (!g_active) return;
  g_active = false;
  g_store = {};
  g_detail.reset();
  bridge().close();
}

void setJavaHost(const ArcJavaHost *host) {
  g_java.size = sizeof(g_java);
  g_java.java_host = host;
}

const void *api() {
  if (g_java.java_host) return &g_java;
  return g_active ? &g_api : nullptr;
}

std::string takeLaunch() {
  std::string s;
  s.swap(g_launch);
  return s;
}

}  // namespace arclet::sysapp
