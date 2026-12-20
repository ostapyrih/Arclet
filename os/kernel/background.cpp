#include "kernel/background.h"

#include <stdlib.h>

#include <utility>

namespace arclet::background {

namespace {
constexpr uint32_t kRetryMs = 3000, kSyncMs = 15000, kMoreMs = 1500;
constexpr unsigned kCloudBurst = 8;  // cloud requests between two syncs
constexpr size_t kMaxReports = 16;
}  // namespace

bool Service::ownsInstall() const {
  return (phase_ == Phase::Download || phase_ == Phase::AppUpdate) && !install_done_;
}

void Service::observe(const network::Status &status) {
  if (!ownsInstall() || status.job_id != install_id_ || status.job == network::Job::Downloading) return;
  install_done_ = true;
  install_ok_ = status.job == network::Job::Installed;
  // Preserve a bounded, known storage failure through subsequent foreground jobs.
  const auto &why = status.job_error;
  const bool deficit = why.size() > 5 && why.size() <= 25 && why.rfind("need:",0)==0 &&
                       why.find_first_not_of("0123456789",5)==std::string::npos;
  if (!install_ok_ && (deficit || why=="SD unavailable" || why=="internal unavailable" ||
                       why=="capacity unknown" || why=="installed on other storage" || why=="requires SD"))
    install_error_=why;

}

void Service::startInstall(const std::string &id, Phase phase) {
  install_id_ = id;
  install_error_.clear();
  install_done_ = install_ok_ = false;
  env_.install(id, phase == Phase::Download ? command_.destination : volumes::Destination::DeviceDefault);
  phase_ = phase;
}

void Service::downloading(const network::Status &status, int percent, std::string title) {
  if (title.empty() && status.catalog)
    if (const auto *entry = status.catalog->find(command_.game)) title = env_.title(*entry);
  if (title.empty()) title = env_.installed(command_.game).title;
  if (title == command_.game) title.clear();
  progress_ = {true, std::move(title), percent};
}

void Service::finish(const std::string &error) {
  if (phase_ == Phase::Test || phase_ == Phase::Question) env_.dropTest();
  // A lost response must not reapply a command after a local change.
  env_.setReceipt(std::to_string(command_.job) + ":" + error);
  phase_ = Phase::Idle;
  next_ = env_.millis();
}

void Service::report(int slot, identity::Request request) {
  if (reports_.size() < kMaxReports && env_.linked(slot)) reports_.push_back({slot, std::move(request)});
}

void Service::cancel() {
  ++generation_;
  reports_.clear();
}

bool Service::takeNotice(TestNotice &notice) {
  if (notice_.game.empty()) return false;
  notice = std::exchange(notice_, {});
  return true;
}

bool Service::takeTest(uint64_t &job) {
  if (!test_job_) return false;
  const auto pending = std::exchange(test_job_, 0);
  // Persist the failure recovery receipt before handing execution to a native game.
  // Normal exit replaces it. If the device resets in a test, its next home sync
  // closes this job rather than asking to run it again. Keep the server lease
  // running during execution so an authenticated Testers game can use Database.
  const auto interrupted = std::to_string(pending) + ":test interrupted by restart";
  env_.setReceipt(interrupted);
  if (env_.receipt() != interrupted) {
    env_.dropTest();
    notice_ = {command_.game, 507};
    return false;
  }
  job = pending;
  return true;
}

void Service::answer(bool trusted) {
  if (phase_ != Phase::Question) return;
  if (!trusted) return finish("declined");
  if (!env_.testValid()) {
    notice_ = {command_.game, 410};
    return finish("test expired");
  }
  identity::Request q(identity::Op::Package);
  q.operation = "test";
  q.game = command_.game;
  q.code = command_.code;
  q.job = command_.job;
  if (!env_.submit(slot_, std::move(q))) return finish("busy");
  phase_ = Phase::Test;
  progress_ = {true, {}, -1};
}

void Service::tick(const std::string &open_app) {
  progress_ = {};
  if (phase_ == Phase::Idle) return idle(open_app);
  if (phase_ == Phase::Question) {
    // The question is for the profile that received it.
    if (started_ != generation_ || slot_ != env_.activeSlot()) finish("declined");
    return;
  }
  const auto status = env_.status();
  switch (phase_) {
    case Phase::Waiting:
      // The player's own Store job finishes first, a command may need the same slot.
      if (!env_.storeBusy() && env_.take(command_)) received();
      return;
    case Phase::Report: {
      identity::Reply ignored;
      if (!env_.take(ignored)) return;
      phase_ = Phase::Idle;
      next_ = env_.millis();
      return;
    }
    case Phase::Upload:
      if (!env_.take(command_)) return;
      env_.cloudComplete(command_, started_ == generation_ && slot_ == env_.activeSlot());
      phase_ = Phase::Idle;
      next_ = env_.millis();
      return;
    case Phase::Refresh:
      if (status.remote_detail_loading) return downloading(status);
      return refreshed(status);
    case Phase::Confirm: {
      identity::Reply confirmation;
      if (!env_.take(confirmation)) return downloading(status);
      if (confirmation.status != 200 || confirmation.job != command_.job) {
        phase_ = Phase::Idle;  // leave the running command on the server for redelivery
        return;
      }
      phase_ = Phase::Install;
    }
      [[fallthrough]];
    case Phase::Install:
      if (!env_.storeBusy()) startInstall(command_.game, Phase::Download);
      return downloading(status);
    case Phase::Download:
      observe(status);
      if (!install_done_) return downloading(status, status.job_id == install_id_ ? status.job_progress : -1);
      env_.rescan();
      return finish(install_ok_ ? "" : install_error_.empty() ? "install failed" : install_error_);
    case Phase::AppUpdate:
      observe(status);
      if (!install_done_) return;
      env_.rescan();
      phase_ = Phase::Idle;
      next_ = env_.millis();
      return;
    case Phase::Import: {
      identity::Reply result;
      if (!env_.take(result)) return downloading(status, status.package_progress, status.package_title);
      if (result.status == 0 || result.status == 503 || result.status == 429) {
        phase_ = Phase::Idle;  // interrupted: leave the job running for redelivery
        next_ = env_.millis() + kSyncMs;
        return;
      }
      if (result.status != 200) return finish(result.code.empty() ? "import failed" : result.code);
      env_.rescan();
      return finish("");
    }
    case Phase::Test: {
      identity::Reply result;
      if (!env_.take(result)) return downloading(status, status.package_progress);
      if (started_ != generation_ || slot_ != env_.activeSlot())
        return finish("active profile changed during test download");
      if (result.status != 200) {
        notice_ = {command_.game, result.status};
        // Status 0 means that the transfer was cut off, not refused.
        if (!result.status) return finish("test download interrupted");
        return finish("test download failed (status " + std::to_string(result.status) + ")");
      }
      if (!env_.testValid()) {
        notice_ = {command_.game, 410};
        return finish("test expired");
      }
      test_job_ = command_.job;
      phase_ = Phase::Idle;
      next_ = env_.millis();
      return;
    }
    case Phase::Idle:
    case Phase::Question: return;
  }
}

void Service::idle(const std::string &open_app) {
  if (int32_t(env_.millis() - next_) < 0) return;
  next_ = env_.millis() + kRetryMs;

  // System apps update themselves, one after another, from each fresh catalog.
  std::vector<std::string> updates;
  if (env_.newAppUpdates(updates)) app_updates_ = std::move(updates);
  if (!app_updates_.empty() && !env_.storeBusy()) {
    for (size_t i = 0; i < app_updates_.size(); ++i) {
      if (app_updates_[i] == open_app) continue;  // wait until it is closed
      const std::string id = app_updates_[i];
      app_updates_.erase(app_updates_.begin() + i);
      return startInstall(id, Phase::AppUpdate);
    }
  }

  if (!env_.online()) return;
  if (!open_app.empty() && env_.storeBusy()) return;  // do not slow the Store down
  // Any linked session can deliver owner-authorized tasks. Decisions
  // always use the current profile instead.
  const int active = env_.activeSlot();
  slot_ = active;
  if (!env_.linked(active))
    for (slot_ = 0; slot_ < Profiles::limit; ++slot_)
      if (env_.linked(slot_)) break;
  if (slot_ == Profiles::limit) return;
  if (!reports_.empty()) {
    auto &event = reports_.front();
    if (event.slot != active) reports_.erase(reports_.begin());
    else if (env_.submit(active, event.request)) {
      reports_.erase(reports_.begin());
      phase_ = Phase::Report;
      return;
    }
  }
  started_ = generation_;
  if (cloud_burst_ < kCloudBurst && slot_ == active) {
    const Cloud step = env_.cloudStep(slot_);
    if (step == Cloud::Preparing) {
      next_ = env_.millis();
      return;
    }
    if (step == Cloud::Sent) {
      ++cloud_burst_;
      phase_ = Phase::Upload;
      return;
    }
  }
  cloud_burst_ = 0;
  auto q = env_.inventory();
  syncing_ = slot_ == active;
  if (syncing_) {
    q.action = "home";
    env_.prepareSync(slot_, q);
  }
  sent_ = identity::Request(identity::Op::Sync);
  sent_.award = q.award;
  sent_.play = q.play;
  const auto receipt = env_.receipt();
  const auto sep = receipt.find(':');
  if (sep != std::string::npos) {
    q.job = strtoull(receipt.c_str(), nullptr, 10);
    q.detail = receipt.substr(sep + 1);
    q.outcome = q.detail.empty() ? "done" : "failed";
  }
  if (env_.submit(slot_, std::move(q))) phase_ = Phase::Waiting;
}

void Service::received() {
  phase_ = Phase::Idle;
  next_ = env_.millis() + (env_.cloudUploading() ? 0 : kSyncMs);
  if (started_ != generation_) return;
  const bool current = syncing_ && slot_ == env_.activeSlot();
  // More awards are waiting on either side: ask again soon.
  if (current && env_.completeSync(slot_, sent_, command_) && !env_.cloudUploading()) next_ = env_.millis() + kMoreMs;
  if (command_.status != 200) return;
  unread[slot_] = command_.unread;
  if (command_.job) command();
}

void Service::command() {
  if (command_.destination == volumes::Destination::Invalid) return finish("invalid destination");
  const auto have = env_.installed(command_.game);
  if (have.locked) return finish("protected");
  if (command_.operation == "test") {
    if (!syncing_ || !command_.owner || slot_ != env_.activeSlot()) return finish("declined");
    const int refused = env_.authorizeTest(command_);
    command_.test.reset();
    if (refused) {
      notice_ = {command_.game, refused};
      return finish("test permit rejected");
    }
    question_ = {command_.game, command_.code};
    phase_ = Phase::Question;
    return;
  }
  const auto status = env_.status();
  if (command_.operation == "import") {
    if (!syncing_ || !command_.owner || slot_ != env_.activeSlot()) return finish("declined");
    if (!imported::validId(command_.importRuntime, command_.game)) return finish("unsupported import");
    if (have.found && have.runtime != command_.importRuntime) return finish("different game");
    identity::Request q(identity::Op::Package);
    q.job = command_.job;
    q.game = command_.game;
    // The local selection follows this matched job; runtime and icon are never
    // sent to the server as client-controlled package fields.
    q.operation = command_.operation;
    q.importRuntime = command_.importRuntime;
    q.destination = command_.destination;
    q.packageBytes = command_.packageBytes;
    q.importIcon = std::move(command_.importIcon);
    if (!env_.submit(slot_, std::move(q))) return finish("busy");
    phase_ = Phase::Import;
    return downloading(status);
  }
  if (command_.operation == "remove") return finish(!have.found || env_.remove(command_.game) ? "" : "remove failed");
  if (command_.operation != "install" && command_.operation != "update") return finish("unknown action");
  if (have.runtime != imported::Runtime::Native) return finish("different game");
  if (!have.found && command_.operation == "update") return finish("not installed");
  env_.requestDetail(command_.game);
  phase_ = Phase::Refresh;
  downloading(status);
}

void Service::refreshed(const network::Status &status) {
  const auto *entry =
      status.remote_detail && status.remote_detail->id == command_.game ? status.remote_detail.get() : nullptr;
  if (!entry || entry->system) return finish("catalog unavailable");
  const auto have = env_.installed(command_.game);
  const auto why = env_.misfit(*entry, command_.destination);
  if (why == "incompatible" || why == "installed on other storage" || why == "SD unavailable" || why == "internal unavailable") return finish(why);
  if (have.found && have.version >= entry->version) return finish("");
  if (!why.empty()) return finish(why);
  auto q = env_.inventory();
  q.job = command_.job;
  q.outcome = "running";
  q.detail = "download";
  if (!env_.submit(slot_, std::move(q))) return finish("busy");
  phase_ = Phase::Confirm;
  downloading(status);
}

}  // namespace arclet::background
