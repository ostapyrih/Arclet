// The kernel's background service against a scripted system: no radio, files or screen.
#include "kernel/background.h"

#include <cassert>
#include <cstdio>
#include <map>
#include <optional>

// The catalog itself is tested by run_store.py.
const arclet::store::Entry *arclet::store::Catalog::find(const std::string &) const { return nullptr; }

using namespace arclet;
using background::Cloud;
using background::Service;

namespace {
struct Fake final : background::Env {
  uint32_t now = 0;
  int slot = 0;
  bool links[Profiles::limit] = {true};
  bool net = true, busy = false, uploading = false;
  network::Status st;
  std::vector<identity::Request> sent;
  std::vector<int> sentSlots;
  std::optional<identity::Reply> reply;
  std::string receipts, why;
  bool denyReceiptWrite = false;
  std::map<std::string, Installed> games;
  std::vector<std::string> installs, removed, updates, details;
  std::vector<Cloud> cloud;
  int scans = 0, completed = 0, refused = 0, dropped = 0;
  bool freshCatalog = false, permit = true, cloudSame = true;

  uint32_t millis() override { return now; }
  int activeSlot() override { return slot; }
  bool linked(int s) override { return links[s]; }
  bool online() override { return net; }
  network::Status status() override { return st; }
  bool submit(int s, identity::Request q) override {
    sent.push_back(std::move(q));
    sentSlots.push_back(s);
    return true;
  }
  bool take(identity::Reply &r) override {
    if (!reply) return false;
    r = std::move(*reply);
    reply.reset();
    return true;
  }
  identity::Request inventory() override { return identity::Request(identity::Op::Sync); }
  void prepareSync(int, identity::Request &) override {}
  bool completeSync(int, const identity::Request &, const identity::Reply &) override { ++completed; return false; }
  std::string receipt() override { return receipts; }
  void setReceipt(const std::string &r) override { if (!denyReceiptWrite) receipts = r; }
  Cloud cloudStep(int) override {
    if (cloud.empty()) return Cloud::Idle;
    const auto step = cloud.front();
    cloud.erase(cloud.begin());
    return step;
  }
  bool cloudUploading() override { return uploading; }
  void cloudComplete(const identity::Reply &, bool same) override { cloudSame = same; }
  Installed installed(const std::string &id) override { return games.count(id) ? games[id] : Installed{}; }
  std::string title(const store::Entry &e) override { return e.name_en; }
  bool remove(const std::string &id) override { removed.push_back(id); return games.erase(id); }
  void rescan() override { ++scans; }
  volumes::Destination checked=volumes::Destination::Invalid, destination=volumes::Destination::Invalid;
  std::string misfit(const store::Entry &, volumes::Destination d) override { checked=d; return why; }
  void requestDetail(const std::string &id) override { details.push_back(id); st.remote_detail_loading = true; }
  bool storeBusy() override { return busy || st.job == network::Job::Downloading; }
  void install(const std::string &id, volumes::Destination d) override {
    destination=d;
    installs.push_back(id);
    st.job = network::Job::Downloading;
    st.job_id = id;
    st.job_progress = 0;
  }
  bool newAppUpdates(std::vector<std::string> &ids) override {
    if (!freshCatalog) return false;
    freshCatalog = false;
    ids = updates;
    return true;
  }
  int authorizeTest(const identity::Reply &) override { return refused; }
  bool testValid() override { return permit; }
  void dropTest() override { ++dropped; }

  void jobEnds(bool ok) { st.job = ok ? network::Job::Installed : network::Job::Failed; }
};

struct Bench {
  Fake env;
  Service service{env};
  void tick(const std::string &app = {}) { env.now += 20; service.tick(app); }
  void later(uint32_t ms, const std::string &app = {}) { env.now += ms; service.tick(app); }
  identity::Reply command(const std::string &operation, const std::string &game) {
    identity::Reply r;
    r.status = 200;
    r.job = 7;
    r.operation = operation;
    r.game = game;
    r.owner = true;
    return r;
  }
  // One sync answered with this command.
  void deliver(identity::Reply r, const std::string &app = {}) {
    later(20000, app);
    env.reply = std::move(r);
    tick(app);
  }
  void detail(const std::string &id, uint32_t version) {
    auto entry = std::make_shared<store::Entry>();
    entry->id = id;
    entry->name_en = "Title";
    entry->version = version;
    env.st.remote_detail = entry;
    env.st.remote_detail_loading = false;
  }
};

void appUpdates() {
  Bench b;
  b.env.net = false;  // updates need only the catalog, not a linked account
  b.env.updates = {"settings", "players", "clock"};
  b.env.freshCatalog = true;
  b.later(5000, "settings");
  assert(b.env.installs == std::vector<std::string>{"players"});  // the open app waits
  assert(b.service.ownsInstall());
  b.tick("settings");
  b.env.jobEnds(false);  // one failure does not stop the others
  b.tick("settings");
  assert(!b.service.ownsInstall());
  b.tick("settings");
  assert(b.env.installs.back() == "clock");
  b.env.jobEnds(true);
  b.tick("settings");
  for (int i = 0; i < 4; ++i) b.later(5000, "settings");
  assert(b.env.installs.size() == 2);
  b.later(5000);  // the app was closed
  assert(b.env.installs.back() == "settings" && b.env.installs.size() == 3);
  b.env.jobEnds(true);
  b.tick();
  for (int i = 0; i < 4; ++i) b.later(5000);
  assert(b.env.installs.size() == 3);
  // The player's own download goes first.
  b.env.busy = b.env.freshCatalog = true;
  b.env.updates = {"players"};
  b.later(5000);
  assert(b.env.installs.size() == 3);
  b.env.busy = false;
  b.later(5000);
  assert(b.env.installs.size() == 4);
  puts("ok   background: every outdated system app, never the open one, after the player's download");
}

void companionInstall(const std::string &app) {
  Bench b;
  auto cmd=b.command("install","pong"); cmd.destination=volumes::Destination::SD;
  b.deliver(cmd, app);
  assert(b.env.details == std::vector<std::string>{"pong"} && b.service.progress().active);
  b.tick(app);
  assert(b.env.installs.empty());
  b.detail("pong", 2);
  b.tick(app);
  assert(b.env.sent.back().outcome == "running" && b.env.sent.back().job == 7);
  auto ok = b.command("", "");
  b.env.reply = ok;
  b.env.busy = true;  // the Store started a download meanwhile
  b.tick(app);
  assert(b.env.installs.empty() && b.service.progress().active);
  b.env.busy = false;
  b.tick(app);
  assert(b.env.installs == std::vector<std::string>{"pong"});
  assert(b.env.checked==cmd.destination && b.env.destination==cmd.destination);
  b.env.st.job_progress = 40;
  b.tick(app);
  assert(b.service.progress().progress == 40);
  b.env.jobEnds(true);
  // The player's next job may overwrite the slot before our tick: the result is kept.
  b.service.observe(b.env.st);
  b.env.st.job_id = "other";
  b.env.st.job = network::Job::Failed;
  b.tick(app);
  assert(b.env.receipts == "7:" && b.env.scans == 1 && !b.service.progress().active);
  b.tick(app);
  assert(b.env.sent.back().outcome == "done" && b.env.sent.back().job == 7);
}

void refusals() {
  struct Case { const char *op, *game, *why; uint32_t have; const char *receipt; };
  for (const Case &c : {Case{"install", "pong", "incompatible", 0, "7:incompatible"},
                        Case{"install", "pong", "need:99", 0, "7:need:99"},
                        Case{"update", "pong", "", 0, "7:not installed"},
                        Case{"install", "pong", "need:99", 5, "7:"},  // already current
                        Case{"sing", "pong", "", 0, "7:unknown action"}}) {
    Bench b;
    b.env.why = c.why;
    if (c.have) b.env.games["pong"] = {true, false, imported::Runtime::Native, c.have, "Pong"};
    b.deliver(b.command(c.op, c.game));
    if (!b.env.details.empty()) {
      b.detail("pong", 2);
      b.tick();
    }
    assert(b.env.receipts == c.receipt && b.env.installs.empty());
  }
  Bench b;
  b.env.games["store"] = {true, true, imported::Runtime::Native, 1, "Store"};
  b.deliver(b.command("remove", "store"));
  assert(b.env.receipts == "7:protected" && b.env.removed.empty());
  b.env.games["pong"] = {true, false, imported::Runtime::Native, 1, "Pong"};
  b.deliver(b.command("remove", "pong"));
  assert(b.env.receipts == "7:" && b.env.removed.size() == 1);
}

void trust() {
  Bench b;
  b.env.games.clear();
  auto test = b.command("test", "draft");
  test.code = "ABCD";
  b.deliver(test, "store");
  // The question waits for the home screen, however long the app stays open.
  const auto requests = b.env.sent.size();
  for (int i = 0; i < 5; ++i) b.later(20000, "store");
  assert(b.service.question() && b.service.question()->code == "ABCD" && b.env.sent.size() == requests);
  uint64_t job = 0;
  background::TestNotice notice;
  b.service.answer(true);
  assert(!b.service.question() && b.env.sent.back().operation == "test" && b.env.sent.back().code == "ABCD");
  b.tick();
  b.env.reply = b.command("", "");
  b.tick();
  assert(b.service.takeTest(job) && job == 7 && !b.service.takeTest(job) && !b.env.dropped);

  // Simulate a reboot after execution was handed to the native game but
  // before the normal exit handler could persist completion.
  assert(b.env.receipts == "7:test interrupted by restart");
  Bench noStorage;
  noStorage.env.denyReceiptWrite = true;
  noStorage.deliver(noStorage.command("test", "draft"));
  noStorage.service.answer(true);
  noStorage.tick();
  noStorage.env.reply = noStorage.command("", "");
  noStorage.tick();
  uint64_t blocked = 0;
  assert(!noStorage.service.takeTest(blocked) && !blocked && noStorage.env.dropped == 1);
  assert(noStorage.service.takeNotice(notice) && notice.status == 507);

  Bench rebooted;
  rebooted.env.receipts = b.env.receipts;  // NVS survives the reset.
  rebooted.later(20000);
  assert(rebooted.env.sent.back().job == 7 &&
         rebooted.env.sent.back().outcome == "failed" &&
         rebooted.env.sent.back().detail == "test interrupted by restart");

  b.deliver(test);
  b.service.answer(false);
  assert(b.env.receipts == "7:declined" && b.env.dropped == 1 && !b.service.takeNotice(notice));
  b.deliver(test);
  b.env.permit = false;
  b.service.answer(true);
  assert(b.service.takeNotice(notice) && notice.status == 410 && b.env.receipts == "7:test expired");
  b.env.permit = true;

  b.deliver(test);
  b.env.slot = 1;  // another player is at the console now
  b.tick();
  assert(!b.service.question() && b.env.receipts == "7:declined");
  b.env.slot = 0;
  b.deliver(test);
  b.service.answer(true);
  b.env.slot = 1;
  b.env.reply = b.command("", "");
  b.tick();
  assert(!b.service.takeTest(job) && b.env.receipts.find("profile changed") != std::string::npos);
  b.env.slot = 0;
  b.env.refused = 403;
  b.deliver(test);
  assert(!b.service.question() && b.service.takeNotice(notice) && notice.status == 403);
  test.owner = false;
  b.env.refused = 0;
  b.deliver(test);
  assert(!b.service.question() && b.env.receipts == "7:declined");
}

void cloudAndProfiles() {
  Bench b;
  b.env.cloud = {Cloud::Preparing, Cloud::Preparing, Cloud::Sent};
  b.later(5000);
  b.tick();
  b.tick();  // a large save is prepared on consecutive ticks, without a pause
  assert(b.env.cloud.empty() && b.env.sent.empty());
  b.service.cancel();
  b.env.reply = b.command("", "");
  b.tick();
  assert(!b.env.cloudSame);

  // Endless uploads still let a sync through.
  b.env.cloud.assign(40, Cloud::Sent);
  for (int i = 0; i < 40 && b.env.sent.empty(); ++i) {
    b.env.reply = b.command("", "");
    b.tick();
  }
  assert(!b.env.sent.empty() && b.env.sent.back().action == "home");
  b.env.cloud.clear();

  // A command that arrives after the profile was erased is dropped for redelivery.
  Bench c;
  c.later(5000);
  c.service.cancel();
  auto remove = c.command("remove", "pong");
  c.env.games["pong"] = {true, false, imported::Runtime::Native, 1, "Pong"};
  c.env.reply = remove;
  c.tick();
  assert(c.env.removed.empty() && c.env.receipts.empty() && !c.env.completed);

  // With an unlinked profile, another linked one still receives tasks, but nothing else is sent.
  Bench d;
  d.env.slot = 1;
  d.later(5000);
  assert(d.env.sentSlots.back() == 0 && d.env.sent.back().action != "home");
  d.service.report(1, identity::Request(identity::Op::Social));
  d.env.reply = d.command("", "");
  d.env.reply->job = 0;
  d.env.reply->unread = 3;
  d.tick();
  assert(d.service.unread[0] == 3 && !d.env.completed);

  Bench e;
  e.env.net = false;
  for (int i = 0; i < 9; ++i) e.later(5000);
  assert(e.env.sent.empty());
  e.env.net = true;
  e.env.busy = true;
  e.later(5000, "store");
  assert(e.env.sent.empty());  // the open Store is downloading
  e.later(5000);
  assert(e.env.sent.size() == 1);
}
void companionImport() {
  using imported::Runtime;
  using identity::Op;
  constexpr const char *id = "java-0100000000000000";
  Bench b;
  auto cmd = b.command("import", id);
  cmd.importRuntime = Runtime::JavaMe;
  cmd.importIcon = {7};
  cmd.destination=volumes::Destination::Internal; cmd.packageBytes=1200;
  b.deliver(cmd);
  const auto &req = b.env.sent.back();
  assert(req.destination==cmd.destination && req.packageBytes==1200);
  assert(req.op == Op::Package && req.game == id && req.job == 7 &&
         req.operation == "import" && req.importRuntime == Runtime::JavaMe && req.importIcon == cmd.importIcon);
  b.env.reply = identity::Reply{};
  b.env.reply->status = 200;
  b.tick();
  assert(b.env.scans == 1 && b.env.sent.back().job == 7);
  for (int bad = 0; bad != 3; ++bad) {
    Bench c;
    auto wrong = cmd;
    if (bad == 0) wrong.importRuntime = Runtime::Unknown;
    if (bad == 1) wrong.owner = false;
    if (bad == 2) c.env.games[id] = {true, false, Runtime::Native, 1, "Native"};
    c.deliver(wrong);
    for (const auto &request : c.env.sent) assert(request.op != Op::Package);
  }
  puts("ok   background: only a matching owner-scoped import job reaches package receipt");
}
}  // namespace

int main() {
  appUpdates();
  companionInstall("");
  companionInstall("store");
  companionImport();
  refusals();
  puts("ok   background: Companion install, removal and refusals, on the home screen and in an app");
  trust();
  puts("ok   background: the test question waits for home and belongs to its profile");
  cloudAndProfiles();
  puts("ok   background: cloud steps, erased and unlinked profiles, offline");
}
