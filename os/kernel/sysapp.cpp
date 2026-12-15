#include "kernel/sysapp.h"

#include <string.h>

#include <vector>

#include "engine/api.h"
#include "launcher/launcher.h"

namespace arclet::sysapp {

namespace {
launcher::LauncherHost *g_host = nullptr;
bool g_active = false;
std::string g_launch;

// The snapshot the pointers in ArcStoreStatus / ArcStoreGame point into.
launcher::StoreInfo g_snap;
launcher::StoreGame g_detail;
std::vector<const launcher::StoreGame *> g_games;  // games only: apps are not listed
bool g_online = false;

void storeStatus(ArcStoreStatus *out) {
  engine::CriticalGameCall guard;
  auto next = g_host->storeBrowse(g_snap.page_generation);
  if (next.page_generation && next.page_generation == g_snap.page_generation)
    next.games = std::move(g_snap.games);
  g_snap = std::move(next);
  g_online = g_host->net().state == launcher::NetInfo::CONNECTED;
  g_games.clear();
  for (auto &g : g_snap.games)
    if (!g.system) g_games.push_back(&g);
  *out = ArcStoreStatus{};
  out->state = uint8_t(g_snap.state);
  out->cached = g_snap.cached;
  out->online = g_online;
  out->job = uint8_t(g_snap.job);
  out->progress = g_snap.progress;
  out->count = uint32_t(g_games.size());
  out->date = g_snap.date.c_str();
  out->error = g_snap.error.c_str();
  out->job_id = g_snap.job_id.c_str();
  out->job_error = g_snap.job_error.c_str();
}

static int storeRow(const launcher::StoreGame &g, ArcStoreGame *out) {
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
  return i < g_games.size() ? storeRow(*g_games[i], out) : 0;
}
void storePage(uint32_t page) {
  engine::CriticalGameCall guard;
  g_host->storePage(page);
  if (!page) { g_snap = {}; g_games.clear(); g_detail = {}; }
}
void storePageInfo(uint32_t *page, uint32_t *pages) {
  *page = g_snap.page;
  *pages = g_snap.pages;
}
void storeDetail(const char *id) {
  engine::CriticalGameCall guard;
  g_host->storeDetail(id ? id : "");
}
int storeDetailStatus(ArcStoreGame *out) {
  engine::CriticalGameCall guard;
  int status = g_host->storeDetailStatus(g_detail);
  return status == 1 ? storeRow(g_detail, out) : status;
}

void storeRefresh() {
  storePage(0);
  storePage(1);
}
void storeInstall(const char *id) {
  engine::CriticalGameCall guard;
  g_host->storeInstall(id ? id : "");
}
void launchAfter(const char *id) {
  engine::CriticalGameCall guard;
  g_launch = id ? id : "";
}

ArcSystemApi g_api;
ArcSystemApi g_java;
}  // namespace

void begin(launcher::LauncherHost &host) { g_host = &host; }

void setActive(bool on) {
  if (!on && g_active && g_host) storePage(0);
  g_active = on;
}
void setJavaHost(const ArcJavaHost *host) {
  g_java.size = sizeof(g_java);
  g_java.java_host = host;
}

const void *api() {
  if (g_java.java_host) return &g_java;
  if (!g_active || !g_host) return nullptr;
  g_api = ArcSystemApi{};
  g_api.size = sizeof(ArcSystemApi);
  g_api.ui = launcher::appUi(&engine::api(), *g_host);
  g_api.store_status = storeStatus;
  g_api.store_game = storeGame;
  g_api.store_refresh = storeRefresh;
  g_api.store_install = storeInstall;
  g_api.launch_after = launchAfter;
  g_api.store_page = storePage;
  g_api.store_page_info = storePageInfo;
  g_api.store_detail = storeDetail;
  g_api.store_detail_status = storeDetailStatus;
  return &g_api;
}

std::string takeLaunch() {
  std::string s;
  s.swap(g_launch);
  return s;
}

}  // namespace arclet::sysapp
