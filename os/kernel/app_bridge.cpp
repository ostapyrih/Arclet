#include "kernel/app_bridge.h"

#include <algorithm>
#include <utility>

namespace arclet::sysapp {

using launcher::NetInfo;
using launcher::StoreGame;
using launcher::StoreInfo;

uint32_t permissionFor(Op op) {
  switch (op) {
    case Op::StorePage:
    case Op::StoreDetail:
    case Op::StoreInstall: return ARC_PERM_STORE;
    case Op::WifiScan:
    case Op::WifiJoin:
    case Op::WifiForget: return ARC_PERM_WIFI;
  }
  return ~0u;
}

// ---------------- the kernel's main task

void AppBridge::open(launcher::LauncherHost &host, uint32_t permissions) {
  close();
  host_ = &host;
  permissions_ = permissions;
  publishState();
}

void AppBridge::close() {
  if (!host_) return;
  service();
  if (allowed(ARC_PERM_STORE)) host_->storePage(0);
  host_ = nullptr;
  permissions_ = 0;
  std::lock_guard<std::mutex> lock(mutex_);
  posted_ = served_ = 0;
  net_fresh_ = store_fresh_ = {};
  net_ = {};
  store_ = {};
  detail_asked_ = false;
}

// The lock is never held while the host works: its calls may take the network's own locks
// or write to flash.
void AppBridge::service() {
  if (!host_) return;
  for (;;) {
    Request request;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (!count_) break;
      request = queue_[head_];
      auto &secret = queue_[head_].secret;  // a Wi-Fi password: do not leave it behind
      std::fill(secret.begin(), secret.end(), '\0');
      queue_[head_] = {};
      head_ = (head_ + 1) % kQueue;
      --count_;
    }
    run(request);
    std::fill(request.secret.begin(), request.secret.end(), '\0');
    std::lock_guard<std::mutex> lock(mutex_);
    ++served_;
  }
  const uint32_t now = env_.millis();
  bool net, store, state;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    net = due(net_fresh_, now);
    store = due(store_fresh_, now);
    state = now - state_at_ >= env_.refresh_ms;
  }
  if (state) publishState();
  if (net) publishNet();
  if (store) publishStore();
}

bool AppBridge::due(const Fresh &f, uint32_t now) const {
  return f.wanted && (!f.ready || f.served != served_ || now - f.at >= env_.refresh_ms);
}

void AppBridge::run(Request &r) {
  switch (r.op) {
    case Op::StorePage:
      if (!r.number) {
        std::lock_guard<std::mutex> lock(mutex_);
        store_ = {};
        detail_asked_ = false;
      }
      host_->storePage(r.number);
      break;
    case Op::StoreDetail:
      {
        std::lock_guard<std::mutex> lock(mutex_);
        store_.detail.reset();
        store_.detail_status = 0;
        detail_asked_ = !r.text.empty();
      }
      host_->storeDetail(r.text);
      break;
    case Op::StoreInstall: host_->storeInstall(r.text); break;
    case Op::WifiScan: host_->netScan(); break;
    case Op::WifiJoin: host_->netJoin(r.text, r.secret); break;
    case Op::WifiForget: host_->netForget(); break;
  }
}

void AppBridge::publishState() {
  ArcSystemState s = {};
  const int battery = host_->battery();
  s.battery = int8_t(battery < 0 ? -1 : std::min(battery, 100));
  s.wifi = uint8_t(host_->netState());
  s.language = uint8_t(host_->setting("lang"));
  s.clock = int16_t(launcher::localMinutes(host_->unixTime(), s.language));
  std::lock_guard<std::mutex> lock(mutex_);
  state_ = s;
  state_at_ = env_.millis();
}

void AppBridge::publishNet() {
  NetInfo next = host_->net();
  std::lock_guard<std::mutex> lock(mutex_);
  net_ = std::move(next);
  net_fresh_.ready = true;
  net_fresh_.served = served_;
  net_fresh_.at = env_.millis();
}

void AppBridge::publishStore() {
  Store old;
  bool detail;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    old = store_;
    detail = detail_asked_;
  }
  Store next;
  next.info = host_->storeBrowse(old.info.page_generation);
  if (old.games && next.info.page_generation && next.info.page_generation == old.info.page_generation) {
    next.games = old.games;
  } else {
    auto &all = next.info.games;
    all.erase(std::remove_if(all.begin(), all.end(), [](const StoreGame &g) { return g.system; }), all.end());
    next.games = std::make_shared<std::vector<StoreGame>>(std::move(all));
  }
  next.info.games = {};
  next.online = host_->netState() == NetInfo::CONNECTED;
  if (detail) {
    StoreGame game;
    next.detail_status = host_->storeDetailStatus(game);
    if (next.detail_status == 1) next.detail = std::make_shared<StoreGame>(std::move(game));
  }
  std::lock_guard<std::mutex> lock(mutex_);
  store_ = std::move(next);
  store_fresh_.ready = true;
  store_fresh_.served = served_;
  store_fresh_.at = env_.millis();
}

// ---------------- the app's task

bool AppBridge::post(Op op, const std::string &text, const std::string &secret, uint32_t number) {
  if (!allowed(permissionFor(op))) return false;
  for (;;) {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (count_ < kQueue) {
        queue_[(head_ + count_) % kQueue] = Request{op, number, text, secret};
        ++count_;
        ++posted_;
        break;
      }
    }
    if (env_.closing()) return false;
    env_.pause();
  }
  if (env_.inline_service) service();
  return true;
}

// Marks the snapshot as read, and waits for the first one and for the app's own requests.
void AppBridge::await(std::unique_lock<std::mutex> &lock, Fresh &f) {
  f.wanted = true;
  if (env_.inline_service) {
    lock.unlock();
    service();
    lock.lock();
    return;
  }
  // No time limit: an empty answer would look like "no Wi-Fi". The main task serves the
  // app until HOME, and HOME ends the wait.
  while ((!f.ready || f.served != posted_) && !env_.closing()) {
    lock.unlock();
    env_.pause();
    lock.lock();
  }
}

ArcSystemState AppBridge::state() {
  if (env_.inline_service) service();
  std::lock_guard<std::mutex> lock(mutex_);
  return state_;
}

NetInfo AppBridge::net() {
  if (!allowed(ARC_PERM_WIFI)) return {};
  std::unique_lock<std::mutex> lock(mutex_);
  await(lock, net_fresh_);
  return net_;
}

AppBridge::Store AppBridge::store() {
  if (!allowed(ARC_PERM_STORE)) return {};
  std::unique_lock<std::mutex> lock(mutex_);
  await(lock, store_fresh_);
  return store_;
}

}  // namespace arclet::sysapp
