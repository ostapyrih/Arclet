#include "kernel/volumes.h"
#include "kernel/online.h"

#include <string.h>

#include <string>

#include <arclet/system_api.h>

#include "hal/net.h"
#include "hal/storage.h"
#include "kernel/network.h"
#include "kernel/settings.h"
#include "kernel/store/catalog.h"
#include "kernel/studio_link.h"

#ifndef ARCLET_DEV_MODE
#define ARCLET_DEV_MODE 0  // release: https only
#endif

namespace arclet::online {

namespace {
ArcManifest g_game = {};
bool g_net = false;  // this game may go online

std::string dirOf(const char *id) { return std::string("/") + id + ".d"; }

bool goodName(const char *n) {
  const size_t len = n ? strlen(n) : 0;
  if (!len || len > 24 || n[0] == '.') return false;
  for (const char *p = n; *p; p++)
    if (!((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '_' || *p == '.' || *p == '-')) return false;
  return true;
}

uint32_t used(const std::string &dir, const char *except) {
  uint32_t n = 0;
  for (auto &e : hal::fsStorage().list(dir.c_str()))
    if (!except || e.name != except) n += e.size;
  return n;
}

struct Into {
  uint8_t *buf;
  uint32_t size, got = 0;
  bool overflow = false;
};
bool into(void *ctx, const uint8_t *d, size_t n) {
  auto *t = static_cast<Into *>(ctx);
  if (t->got + n > t->size) return !(t->overflow = true);
  memcpy(t->buf + t->got, d, n);
  t->got += uint32_t(n);
  return true;
}
}  // namespace

bool wantsNet(const ArcManifest &m) { return m.permissions & ARC_PERMIT_NET; }

bool allowed(const char *id) {
  return settings::get().net_allowed.find("," + std::string(id) + ",") != std::string::npos;
}

void setAllowed(const char *id, bool on) {
  std::string &a = settings::get().net_allowed;
  const std::string key = "," + std::string(id) + ",";
  const size_t at = a.find(key);
  if (on && at == std::string::npos) a = (a.empty() ? "," : a) + id + ",";
  if (!on && at != std::string::npos) a.erase(at, key.size() - 1);
  if (a == ",") a.clear();
  settings::save();
}

void beginGame(const ArcManifest &m) {
  g_game = m;
  g_game.id[sizeof g_game.id - 1] = g_game.net_hosts[sizeof g_game.net_hosts - 1] = 0;
  g_net = wantsNet(m) && allowed(g_game.id);
}
void endGame() {
  g_game = ArcManifest{};
  g_net = false;
}

void eraseContent(const char *id) {
  const std::string dir = dirOf(id);
  for (auto &e : hal::fsStorage().list(dir.c_str())) hal::fsStorage().remove((dir + "/" + e.name).c_str());
}

int status() {
  if (studio_link::active()) return ARC_NET_ONLINE;  // Studio answers in the place of the network
  if (!g_net) return ARC_NET_DENIED;
  switch (network::status().wifi) {
    case network::Wifi::Connected: return ARC_NET_ONLINE;
    case network::Wifi::Connecting: return ARC_NET_CONNECTING;
    default: return ARC_NET_OFF;
  }
}

uint32_t timeUnix() { return hal::net::timeValid() ? uint32_t(hal::net::unixTime()) : 0; }

int32_t httpGet(const char *url, void *buf, uint32_t size, int32_t *status) {
  if (!g_net) return ARC_NET_EDENIED;
  if (!store::urlAllowed(url, g_game.net_hosts, ARCLET_DEV_MODE)) return ARC_NET_EHOST;
  if (hal::net::state() != hal::net::State::Connected) return ARC_NET_EOFFLINE;
  Into t{static_cast<uint8_t *>(buf), size};
  const int st = hal::net::httpGet(url, into, &t);
  if (status) *status = st;
  if (t.overflow) return ARC_NET_ETOOBIG;
  if (st != 200) return ARC_NET_EFAIL;
  return int32_t(t.got);
}

int32_t contentSave(const char *name, const void *data, uint32_t size) {
  if (!g_game.id[0] || !goodName(name)) return ARC_CONTENT_EBADNAME;
  const std::string dir = dirOf(g_game.id);
  if (used(dir, name) + size > ARC_CONTENT_QUOTA) return ARC_CONTENT_EQUOTA;
  hal::fsStorage().mkdir(dir.c_str());
  return hal::fsStorage().writeAtomic((dir + "/" + name).c_str(), data, size) ? int32_t(size) : ARC_CONTENT_EIO;
}

int32_t contentLoad(const char *name, uint32_t offset, void *buf, uint32_t size) {
  if (!g_game.id[0] || !goodName(name)) return ARC_CONTENT_EBADNAME;
  const int32_t n = hal::fsStorage().readAt((dirOf(g_game.id) + "/" + name).c_str(), offset, buf, size);
  return n < 0 ? 0 : n;
}

int32_t contentSize(const char *name) {
  if (!g_game.id[0] || !goodName(name)) return ARC_CONTENT_EBADNAME;
  for (auto &e : hal::fsStorage().list(dirOf(g_game.id).c_str()))
    if (e.name == name) return int32_t(e.size);
  return 0;
}

int32_t contentErase(const char *name) {
  if (!g_game.id[0] || !goodName(name)) return ARC_CONTENT_EBADNAME;
  const std::string p = dirOf(g_game.id) + "/" + name;
  return hal::fsStorage().exists(p.c_str()) && hal::fsStorage().remove(p.c_str()) ? 1 : 0;
}

}  // namespace arclet::online
