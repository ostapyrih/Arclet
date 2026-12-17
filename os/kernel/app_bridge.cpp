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
    case Op::SetLanguage:
    case Op::SetVolume:
    case Op::SetBrightness:
    case Op::SetTheme:
    case Op::NameAsk:
    case Op::NameChange: return ARC_PERM_SETTINGS;
    case Op::PadPair:
    case Op::PadCancel:
    case Op::PadForget: return ARC_PERM_GAMEPAD;
    case Op::UpdateCheck:
    case Op::UpdateInstall: return ARC_PERM_UPDATE;
    case Op::StorageMeasure:
    case Op::FileList:
    case Op::FileMove:
    case Op::FileDelete:
    case Op::DefaultCard:
    case Op::CardFormat: return ARC_PERM_STORAGE;
    case Op::FactoryReset: return ARC_PERM_RESET;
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
  if (name_now_.state == ARC_NAME_WAITING) host_->idAbandon();
  name_now_ = {};
  host_ = nullptr;
  permissions_ = 0;
  std::lock_guard<std::mutex> lock(mutex_);
  posted_ = served_ = 0;
  net_ = {}, pad_ = {}, update_ = {}, prefs_ = {}, info_ = {}, name_ = {};
  files_.reset();
  store_fresh_ = {};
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
    const int result = run(request);
    std::fill(request.secret.begin(), request.secret.end(), '\0');
    std::lock_guard<std::mutex> lock(mutex_);
    result_ = result;
    ++served_;
  }
  if (name_now_.state == ARC_NAME_WAITING) pollName();
  const uint32_t now = env_.millis();
  bool store, state;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    store = due(store_fresh_, now);
    state = now - state_at_ >= env_.refresh_ms;
  }
  if (state) publishState();
  if (store) publishStore();
  publish(net_, [&] { return host_->net(); });
  publish(pad_, [&] { return host_->pad(); });
  publish(update_, [&] { return host_->update(); });
  publish(name_, [&] { return name_now_; });
  publish(prefs_, [&] {
    Prefs p;
    p.language = host_->setting("lang");
    p.volume = host_->setting("volume");
    p.brightness = host_->setting("bright");
    p.theme = host_->setting("theme");
    p.themes = host_->themeCount();
    p.theme_name = host_->themeName(p.theme);
    return p;
  });
  publish(info_, [&] {
    Info i;
    i.system = host_->info();
    i.name = host_->consoleName();
    i.can_format = host_->canFormatCard();
    for (auto type : {volumes::Games, volumes::Apps, volumes::Saves})
      if (host_->defaultCard(type)) i.on_card |= uint8_t(1u << type);
    return i;
  });
}

template <class T, class Take>
void AppBridge::publish(Snapshot<T> &s, Take take) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!due(s.fresh, env_.millis())) return;
  }
  auto next = std::make_shared<const T>(take());
  std::lock_guard<std::mutex> lock(mutex_);
  s.data.swap(next);  // the old one is freed after the lock
  s.fresh.ready = true;
  s.fresh.served = served_;
  s.fresh.at = env_.millis();
}

bool AppBridge::due(const Fresh &f, uint32_t now) const {
  return f.wanted && (!f.ready || f.served != served_ || now - f.at >= env_.refresh_ms);
}

int AppBridge::run(Request &r) {
  const auto set = [&](const char *key, int low, int high) {
    const int value = int(r.number);
    if (value < low || value > high) return 0;
    host_->setSetting(key, value);
    return 1;
  };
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
    case Op::SetLanguage: return set("lang", 0, ARC_LANG_COUNT - 1);
    case Op::SetVolume: return set("volume", 0, 10);
    case Op::SetBrightness: return set("bright", 1, 4);
    case Op::SetTheme: return set("theme", 0, host_->themeCount() - 1);
    case Op::NameAsk:
    case Op::NameChange: askName(r); break;
    case Op::PadPair: host_->padPair(); break;
    case Op::PadCancel: host_->padCancel(); break;
    case Op::PadForget: host_->padForget(); break;
    case Op::UpdateCheck: host_->updateCheck(); break;
    case Op::UpdateInstall: host_->updateInstall(); break;
    case Op::StorageMeasure: host_->refreshStorageInfo(); break;
    case Op::FileList: {
      if (r.number >= ARC_FILES_KINDS) return 0;
      files_kind_ = volumes::Type(r.number);
      auto next = std::make_shared<const Files>(host_->files(files_kind_));
      std::lock_guard<std::mutex> lock(mutex_);
      files_.swap(next);
      break;
    }
    case Op::FileMove: return changeFile(r.number, true);
    case Op::FileDelete: return changeFile(r.number, false);
    case Op::DefaultCard:
      return r.number < ARC_FILES_KINDS && host_->setDefaultCard(volumes::Type(r.number), r.flag);
    case Op::CardFormat: return host_->formatCard();
    case Op::FactoryReset: host_->factoryReset(); break;
  }
  return 1;
}

// The app names a row of the list it was given; what is in that row only the kernel decides.
int AppBridge::changeFile(uint32_t index, bool move) {
  Shared<Files> files;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    files = files_;
  }
  return files && index < files->size() && host_->changeFile(files_kind_, (*files)[index], move);
}

void AppBridge::askName(const Request &r) {
  if (name_now_.state == ARC_NAME_WAITING) return;  // one question at a time
  name_now_ = {};
  name_now_.linked = host_->idLinked();
  name_now_.state = ARC_NAME_DONE;
  if (!name_now_.linked) return;
  identity::Request q(identity::Op::ConsoleName);
  q.action = r.op == Op::NameAsk ? "get" : "rename";
  q.text = r.text;
  if (host_->idSubmit(q)) name_now_.state = ARC_NAME_WAITING;
}

void AppBridge::pollName() {
  identity::Reply reply;
  if (!host_->idTake(reply)) return;
  name_now_.state = ARC_NAME_DONE;
  name_now_.status = reply.status;
  name_now_.owner = reply.owner;
  name_now_.name = reply.value;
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
  uint32_t sequence;
  return enqueue(Request{op, number, text, secret, false}, sequence);
}

int AppBridge::call(Op op, uint32_t number, bool flag) {
  uint32_t sequence;
  if (!enqueue(Request{op, number, {}, {}, flag}, sequence)) return 0;
  for (;;) {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (served_ == sequence) return result_;
    }
    if (env_.closing()) return 0;
    env_.pause();
  }
}

// Only the app's task adds requests, so after call() the last one done is its own.
bool AppBridge::enqueue(Request &&request, uint32_t &sequence) {
  if (!allowed(permissionFor(request.op))) return false;
  for (;;) {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (count_ < kQueue) {
        queue_[(head_ + count_) % kQueue] = std::move(request);
        ++count_;
        sequence = ++posted_;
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

template <class T>
AppBridge::Shared<T> AppBridge::read(Snapshot<T> &s, uint32_t permission) {
  static const Shared<T> none = std::make_shared<const T>();
  if (!allowed(permission)) return none;
  std::unique_lock<std::mutex> lock(mutex_);
  await(lock, s.fresh);
  return s.data ? s.data : none;
}

AppBridge::Shared<AppBridge::Files> AppBridge::files() {
  std::lock_guard<std::mutex> lock(mutex_);
  return files_;
}

AppBridge::Store AppBridge::store() {
  if (!allowed(ARC_PERM_STORE)) return {};
  std::unique_lock<std::mutex> lock(mutex_);
  await(lock, store_fresh_);
  return store_;
}

}  // namespace arclet::sysapp

namespace arclet::sysapp {
template AppBridge::Shared<launcher::NetInfo> AppBridge::read(Snapshot<launcher::NetInfo> &, uint32_t);
template AppBridge::Shared<launcher::PadInfo> AppBridge::read(Snapshot<launcher::PadInfo> &, uint32_t);
template AppBridge::Shared<launcher::UpdateInfo> AppBridge::read(Snapshot<launcher::UpdateInfo> &, uint32_t);
template AppBridge::Shared<AppBridge::Prefs> AppBridge::read(Snapshot<Prefs> &, uint32_t);
template AppBridge::Shared<AppBridge::Info> AppBridge::read(Snapshot<Info> &, uint32_t);
template AppBridge::Shared<AppBridge::Name> AppBridge::read(Snapshot<Name> &, uint32_t);
}  // namespace arclet::sysapp
