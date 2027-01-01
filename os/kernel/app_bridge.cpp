#include "kernel/app_bridge.h"

#include <string.h>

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
    case Op::StoreGameTargets:
    case Op::StoreInstallTo:
    case Op::StoreInstall: return ARC_PERM_STORE;
    case Op::WifiScan:
    case Op::WifiJoin:
    case Op::WifiForget: return ARC_PERM_WIFI;
    case Op::SetLanguage:
    case Op::SetVolume:
    case Op::SetBrightness:
    case Op::SetTheme:
    case Op::SetZone:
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
    case Op::SetGamePolicy:
    case Op::CardFormat: return ARC_PERM_STORAGE;
    case Op::DevMode:
    case Op::FactoryReset: return ARC_PERM_RESET;
    case Op::GamesLoad:
    case Op::GameDelete:
    case Op::GameErase: return ARC_PERM_GAMES;
    case Op::PlayerSelect:
    case Op::PlayerAdd:
    case Op::PlayerRename:
    case Op::PlayerCanErase:
    case Op::PlayerErase:
    case Op::AwardsLoad: return ARC_PERM_PLAYERS;
    case Op::IdAsk: return 0;  // ask() looks at the question
  }
  return ~0u;
}

uint32_t permissionFor(identity::Op op) {
  switch (op) {
    case identity::Op::Me:
    case identity::Op::Login:
    case identity::Op::Register:
    case identity::Op::Recover:
    case identity::Op::Start:
    case identity::Op::Poll:
    case identity::Op::Finish:
    case identity::Op::Logout:
    case identity::Op::Pending:
    case identity::Op::Accept:
    case identity::Op::Reject: return ARC_PERM_ACCOUNT;
    case identity::Op::Links:
    case identity::Op::Detach:
    case identity::Op::AwardArt: return ARC_PERM_PLAYERS;
    case identity::Op::Social: return ARC_PERM_SOCIAL;
    default: return ~0u;  // the kernel's own
  }
}

AppBridge::Answer::~Answer() {
  for (auto *secret : {&reply.recovery, &reply.code})
    for (volatile char *p = secret->data(), *end = p + secret->size(); p != end; ++p) *p = 0;
}

// ---------------- the kernel's main task

void AppBridge::open(launcher::LauncherHost &host, uint32_t permissions) {
  close();
  host_ = &host;
  permissions_ = permissions;
  if (permissions & (ARC_PERM_ACCOUNT | ARC_PERM_SOCIAL | ARC_PERM_PLAYERS)) {
    auto idle = std::make_shared<Answer>();
    idle->linked = host.idLinked();
    answer_ = std::move(idle);
  }
  publishState();
}

void AppBridge::close() {
  if (!host_) return;
  service();
  if (allowed(ARC_PERM_STORE)) host_->storePage(0);
  if (waiting_) host_->idAbandon();
  if (question_) question_->wipe();
  question_.reset();
  waiting_ = detached_ = false;
  ticket_.clear(), ticket_nick_.clear();
  job_ = 0;
  name_now_ = {};
  host_ = nullptr;
  permissions_ = 0;
  std::lock_guard<std::mutex> lock(mutex_);
  posted_ = served_ = 0;
  net_ = {}, pad_ = {}, update_ = {}, prefs_ = {}, info_ = {}, name_ = {};
  game_policy_ = {};
  library_ = {}, players_ = {};
  files_.reset(), games_.reset(), awards_.reset(), answer_.reset();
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
      auto &next = queue_[head_];
      request.op = next.op, request.number = next.number, request.flag = next.flag;
      request.text.swap(next.text);
      request.secret.swap(next.secret);  // a Wi-Fi password: do not leave it behind
      request.question = std::move(next.question);
      head_ = (head_ + 1) % kQueue;
      --count_;
    }
    const int result = run(request);
    std::fill(request.secret.begin(), request.secret.end(), '\0');
    std::lock_guard<std::mutex> lock(mutex_);
    result_ = result;
    ++served_;
  }
  pollId();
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
  publish(library_, [&] { return Library{uint32_t(host_->gameCount()), host_->gamesRevision()}; });
  publish(players_, [&] {
    Players p;
    if (const auto *now = host_->profiles()) p.profiles = *now;
    for (int i = 0; i < Profiles::limit; ++i)
      if (!p.profiles.names[i].empty() && host_->playerLinked(i)) p.linked |= uint8_t(1u << i);
    p.attached = host_->checkLink() && !detached_;
    return p;
  });
  publish(prefs_, [&] {
    Prefs p;
    p.language = host_->setting("lang");
    p.volume = host_->setting("volume");
    p.brightness = host_->setting("bright");
    p.theme = host_->setting("theme");
    p.themes = host_->themeCount();
    p.zone = host_->setting("tz");
    p.theme_name = host_->themeName(p.theme);
    return p;
  });
  publish(game_policy_, [&] { return GamePolicy{host_->gamesStoragePolicy()}; });
  publish(info_, [&] {
    Info i;
    i.system = host_->info();
    i.name = host_->consoleName();
    i.can_format = host_->canFormatCard();
    i.dev = host_->devInfo();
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
    case Op::StoreGameTargets: return int(host_->storeGameTargets(r.text));
    case Op::StoreInstallTo:
      return r.number <= ARC_GAME_STORAGE_SD && host_->storeInstallTo(r.text, r.number);
    case Op::WifiScan: host_->netScan(); break;
    case Op::WifiJoin: host_->netJoin(r.text, r.secret); break;
    case Op::WifiForget: host_->netForget(); break;
    case Op::SetLanguage: return set("lang", 0, ARC_LANG_COUNT - 1);
    case Op::SetVolume: return set("volume", 0, 10);
    case Op::SetBrightness: return set("bright", 1, 4);
    case Op::SetTheme: return set("theme", 0, host_->themeCount() - 1);
    case Op::SetZone:
      if (!zones::valid(int(r.number))) return 0;
      host_->setSetting("tz", int(r.number));
      host_->setSetting("tz_set", 1);
      break;
    case Op::NameAsk:
    case Op::NameChange: return askName(r);
    case Op::PadPair: host_->padPair(); break;
    case Op::PadCancel: host_->padCancel(); break;
    case Op::PadForget: host_->padForget(); break;
    case Op::UpdateCheck: host_->updateCheck(); break;
    case Op::UpdateInstall: host_->updateInstall(); break;
    case Op::StorageMeasure: host_->refreshStorageInfo(); break;
    case Op::FileList: {
      if (r.number >= ARC_FILES_KINDS) return 0;
      files_kind_ = volumes::Type(r.number);
      keep(files_, std::make_shared<const Files>(host_->files(files_kind_)));
      break;
    }
    case Op::FileMove: return changeFile(r.number, true);
    case Op::FileDelete: return changeFile(r.number, false);
    case Op::DefaultCard:
      return r.number < ARC_FILES_KINDS && host_->setDefaultCard(volumes::Type(r.number), r.flag);
    case Op::SetGamePolicy:
      return r.number <= ARC_GAME_STORAGE_ASK && host_->setGamesStoragePolicy(r.number);
    case Op::CardFormat: return host_->formatCard();
    case Op::DevMode: return host_->setDeveloper(r.flag);
    case Op::FactoryReset: host_->factoryReset(); break;
    case Op::GamesLoad: loadGames(r.number); break;
    // Only games: an id of a system app is not in this list.
    case Op::GameDelete: return !host_->gameById(r.text).id.empty() && host_->deleteGame(r.text);
    case Op::GameErase: return !host_->gameById(r.text).id.empty() && host_->deleteSaves(r.text);
    case Op::PlayerSelect: {
      auto *p = host_->profiles();
      if (!p || r.number >= Profiles::limit || p->names[r.number].empty() || question_ || waiting_) return 0;
      detached_ = false;
      if (int(r.number) != p->active) host_->selectPlayer(int(r.number));
      break;
    }
    case Op::PlayerAdd: {
      auto *p = host_->profiles();
      if (!p || question_ || waiting_) return 0;
      const int slot = p->vacant();
      if (!renamePlayer(slot, r.text)) return 0;
      ++p->count;
      detached_ = false;
      host_->selectPlayer(slot);
      break;
    }
    case Op::PlayerRename: {
      auto *p = host_->profiles();
      return p && !host_->playerLinked(p->active) && renamePlayer(p->active, r.text);
    }
    case Op::PlayerCanErase: return host_->canErasePlayer();
    case Op::PlayerErase:
      if (question_ || waiting_ || (host_->checkLink() && !detached_) || !host_->erasePlayer()) return 0;
      detached_ = false;
      break;
    case Op::AwardsLoad: keep(awards_, std::make_shared<const Awards>(host_->achievements())); break;
    case Op::IdAsk: return askId(r);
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

void AppBridge::loadGames(uint32_t first) {
  auto page = std::make_shared<Games>();
  page->first = first;
  const uint32_t count = uint32_t(host_->gameCount());
  for (uint32_t i = first; i < count && i - first < ARC_GAMES_PAGE; ++i) {
    auto &g = page->list.emplace_back();
    g.entry = host_->game(int(i));
    g.icon = host_->gameIcon(g.entry.id);
    if (g.icon.size() != 256) g.icon.clear();
  }
  keep<Games>(games_, std::move(page));
}

int AppBridge::renamePlayer(int slot, const std::string &name) {
  auto &p = *host_->profiles();
  if (!p.available(slot, name) || !host_->saveName(slot, name)) return 0;
  p.names[slot] = name;
  return 1;
}

// ---- Arclet Network: one question at a time

int AppBridge::askName(const Request &r) {
  if (question_ || waiting_) return 0;
  name_now_ = {};
  name_now_.linked = host_->idLinked();
  name_now_.state = ARC_NAME_DONE;
  if (!name_now_.linked) return 1;
  auto q = std::make_unique<identity::Request>(identity::Op::ConsoleName);
  q->action = r.op == Op::NameAsk ? "get" : "rename";
  q->text = r.text;
  name_now_.state = ARC_NAME_WAITING;
  startAsking(std::move(q));
  return 1;
}

int AppBridge::askId(Request &r) {
  using Id = identity::Op;
  if (!r.question || question_ || waiting_) return 0;
  auto &q = *r.question;
  bool session = false;  // pointless without one
  switch (q.op) {
    case Id::Poll:
    case Id::Finish:
      if (ticket_.empty() || (q.op == Id::Finish && ticket_nick_.empty())) return 0;
      q.ticket = ticket_;
      q.nick = q.op == Id::Finish ? ticket_nick_ : "";
      break;
    case Id::Accept:
    case Id::Reject:
      if (!job_) return 0;
      q.job = job_;
      session = true;
      break;
    case Id::Social: {
      static const char *const actions[] = {"contacts", "profile", "activity", "history", "read", "send",
                                            "request", "accept", "reject", "cancel", "remove", "block", "unblock",
                                            "report", "status", "avatar"};
      if (std::none_of(std::begin(actions), std::end(actions), [&](const char *a) { return q.action == a; })) return 0;
      session = true;
      break;
    }
    case Id::AwardArt:
    case Id::Me:
    case Id::Logout:
    case Id::Pending: session = true; break;
    default: break;
  }
  about_name_ = false;
  asked_ = q.op;
  if (session && !host_->idLinked()) {
    identity::Reply no;
    no.status = 401;
    answered(std::move(no));
    return 1;
  }
  auto waiting = std::make_shared<Answer>();
  waiting->state = ARC_ID_WAITING;
  waiting->linked = host_->idLinked();
  keep<Answer>(answer_, std::move(waiting));
  startAsking(std::move(r.question));
  return 1;
}

void AppBridge::startAsking(std::unique_ptr<identity::Request> question) {
  about_name_ = question->op == identity::Op::ConsoleName;
  question_ = std::move(question);
  asked_at_ = env_.millis();
}

// The network task may still be busy with a question nobody waits for any more.
void AppBridge::pollId() {
  constexpr uint32_t kBusyMs = 20000;
  if (question_) {
    if (host_->idSubmit(*question_)) waiting_ = true;
    else if (host_->netState() == NetInfo::CONNECTED && env_.millis() - asked_at_ < kBusyMs) return;
    question_->wipe();
    question_.reset();
    if (!waiting_) return answered({});
  }
  identity::Reply reply;
  if (waiting_ && host_->idTake(reply)) answered(std::move(reply));
}

void AppBridge::answered(identity::Reply &&reply) {
  using Id = identity::Op;
  waiting_ = false;
  if (about_name_) {
    name_now_.state = ARC_NAME_DONE;
    name_now_.status = reply.status;
    name_now_.owner = reply.owner;
    name_now_.name = reply.value;
    return;
  }
  const bool ok = reply.status == 200;
  if (asked_ == Id::Start) ticket_ = reply.ticket, ticket_nick_.clear();
  if (asked_ == Id::Poll) ticket_nick_ = ok ? reply.nick : "";
  if (asked_ == Id::Finish && ok) ticket_.clear(), ticket_nick_.clear();
  if (asked_ == Id::Pending || asked_ == Id::Accept || asked_ == Id::Reject) job_ = asked_ == Id::Pending ? reply.job : 0;
  if (ok && (asked_ == Id::Detach || (asked_ == Id::Links && reply.nick.empty()))) detached_ = true;
  auto answer = std::make_shared<Answer>();
  answer->state = ARC_ID_DONE;
  answer->linked = host_->idLinked();
  answer->reply = std::move(reply);
  answer->reply.ticket.clear();
  answer->reply.test.reset();
  keep<Answer>(answer_, std::move(answer));
}

void AppBridge::publishState() {
  ArcSystemState s = {};
  const int battery = host_->battery();
  s.battery = int8_t(battery < 0 ? -1 : std::min(battery, 100));
  s.wifi = uint8_t(host_->netState());
  s.power = host_->powerStatus();
  s.developer = host_->developer();
  s.language = uint8_t(host_->setting("lang"));
  s.clock = int16_t(host_->clock());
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
    all.erase(std::remove_if(all.begin(), all.end(), [](const StoreGame &g) { return g.system || g.driver; }), all.end());
    next.games = std::make_shared<std::vector<StoreGame>>(std::move(all));
  }
  auto drivers = host_->store().games;  // the system list, with its install states
  drivers.erase(std::remove_if(drivers.begin(), drivers.end(), [](const StoreGame &g) { return !g.driver; }), drivers.end());
  next.drivers = std::make_shared<std::vector<StoreGame>>(std::move(drivers));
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
  return enqueue(Request{op, number, text, secret, false, nullptr}, sequence);
}

int AppBridge::call(Op op, uint32_t number, bool flag, const std::string &text) {
  return finish(Request{op, number, text, {}, flag, nullptr});
}

int AppBridge::ask(std::unique_ptr<identity::Request> question) {
  if (!question) return 0;
  if (!allowed(permissionFor(question->op))) {
    question->wipe();
    return 0;
  }
  return finish(Request{Op::IdAsk, 0, {}, {}, false, std::move(question)});
}

int AppBridge::finish(Request &&request) {
  uint32_t sequence;
  if (!enqueue(std::move(request), sequence)) return 0;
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

int AppBridge::gamePolicy() {
  return read(game_policy_, allowed(ARC_PERM_STORAGE) ? ARC_PERM_STORAGE : ARC_PERM_STORE)->value;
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
template AppBridge::Shared<AppBridge::Library> AppBridge::read(Snapshot<Library> &, uint32_t);
template AppBridge::Shared<AppBridge::Players> AppBridge::read(Snapshot<Players> &, uint32_t);
}  // namespace arclet::sysapp
