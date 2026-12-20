// Background work of the linked account (PLAN.md 6.5): Arclet ID sync, cloud saves,
// achievements, Companion commands and updates of installed system apps.
//
// The kernel's main task calls tick() from the launcher's frame loop and, while a system
// app is open, from the loop that supervises it. A tick is one short step: HTTPS stays in
// the network task. The service never draws. It publishes progress, questions and notices
// for the home screen. It is not called while a game runs.
#pragma once
#include <stdint.h>

#include <string>
#include <vector>

#include "identity.h"
#include "kernel/network.h"
#include "profiles.h"

namespace arclet::background {

enum class Cloud { Idle, Preparing, Sent };

// Everything the service needs from the system; tests provide their own.
class Env {
 public:
  virtual ~Env() = default;
  virtual uint32_t millis() = 0;
  virtual int activeSlot() = 0;
  virtual bool linked(int slot) = 0;
  virtual bool online() = 0;  // Arclet Network answers

  // The background mailbox of the network task.
  virtual network::Status status() = 0;
  virtual bool submit(int slot, identity::Request request) = 0;
  virtual bool take(identity::Reply &reply) = 0;

  // A sync: what is installed here, then (own profile only) awards and play time.
  virtual identity::Request inventory() = 0;
  virtual void prepareSync(int slot, identity::Request &request) = 0;
  virtual bool completeSync(int slot, const identity::Request &sent, const identity::Reply &reply) = 0;
  virtual std::string receipt() = 0;  // "job:error" of the last finished command
  virtual void setReceipt(const std::string &receipt) = 0;

  virtual Cloud cloudStep(int slot) = 0;
  virtual bool cloudUploading() = 0;
  virtual void cloudComplete(const identity::Reply &reply, bool same_profile) = 0;

  struct Installed {
    bool found = false, locked = false;  // locked: built in or a system app
    imported::Runtime runtime = imported::Runtime::Native;
    uint32_t version = 0;
    std::string title;
  };
  virtual Installed installed(const std::string &id) = 0;
  virtual std::string title(const store::Entry &entry) = 0;
  virtual bool remove(const std::string &id) = 0;
  virtual void rescan() = 0;
  virtual std::string misfit(const store::Entry &entry, volumes::Destination destination) = 0;  // why it cannot be installed; "" = it can

  virtual void requestDetail(const std::string &id) = 0;
  virtual bool storeBusy() = 0;  // the player's own Store request comes first
  virtual void install(const std::string &id, volumes::Destination destination) = 0;
  // True once for every new catalog, with the installed system apps it can update.
  virtual bool newAppUpdates(std::vector<std::string> &ids) = 0;

  // A private test build: the permit belongs to the command just received. Returns 0 or an HTTP-like status.
  virtual int authorizeTest(const identity::Reply &command) = 0;
  virtual bool testValid() = 0;
  virtual void dropTest() = 0;
};

struct Progress {
  bool active = false;
  std::string title;
  int progress = -1;  // -1 while waiting for the download, otherwise 0..100
};

struct TestQuestion {
  std::string game, code;
};
struct TestNotice {
  std::string game;
  int status = 0;
};

class Service {
 public:
  explicit Service(Env &env) : env_(env) {}

  // open_app: the system app on screen; "" on the home screen. It is never updated while open.
  void tick(const std::string &open_app = {});
  const Progress &progress() const { return progress_; }

  // The home screen asks; nothing else happens until answer().
  const TestQuestion *question() const { return phase_ == Phase::Question ? &question_ : nullptr; }
  void answer(bool trusted);
  bool takeNotice(TestNotice &notice);
  bool takeTest(uint64_t &job);  // a verified test build is ready to start

  void report(int slot, identity::Request request);
  void cancel();               // the profile was erased: late replies must not touch the new one
  void observe(const network::Status &status);  // notes the end of the service's own install
  bool ownsInstall() const;    // the single Store job is working for the service

  int unread[Profiles::limit] = {};

 private:
  enum class Phase { Idle, Waiting, Refresh, Confirm, Install, Download, Import, Upload, Question, Test, Report, AppUpdate };
  struct Report { int slot; identity::Request request; };

  void idle(const std::string &open_app);
  void received();
  void command();
  void refreshed(const network::Status &status);
  void downloading(const network::Status &status, int percent = -1, std::string title = {});
  void finish(const std::string &error);
  void startInstall(const std::string &id, Phase phase);

  Env &env_;
  Phase phase_ = Phase::Idle;
  uint32_t next_ = 0;
  unsigned generation_ = 0, started_ = 0, cloud_burst_ = 0;
  int slot_ = 0;
  bool syncing_ = false;
  identity::Request sent_{identity::Op::Sync};
  identity::Reply command_;
  std::vector<Report> reports_;
  std::vector<std::string> app_updates_;
  std::string install_id_, install_error_;
  bool install_done_ = false, install_ok_ = false;
  Progress progress_;
  TestQuestion question_;
  TestNotice notice_;
  uint64_t test_job_ = 0;
};

}  // namespace arclet::background
