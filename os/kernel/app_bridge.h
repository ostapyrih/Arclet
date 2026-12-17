// The border between a system app and the kernel (PLAN.md 6.5). The library, the profiles,
// the settings and the Store job belong to the kernel's main task; the app runs in its own.
// The app side only adds a request to a queue and reads the last published snapshot. The
// main task calls service() from the loop that supervises the app: it carries the requests
// out and publishes what the app has been reading.
//
// A read after a request waits until the request is done and a snapshot taken
// after it is out, so an app never sees a state older than its own last action.
#pragma once
#include <stdint.h>

#include <array>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "launcher/launcher.h"

namespace arclet::sysapp {

enum class Op : uint8_t { StorePage, StoreDetail, StoreInstall, WifiScan, WifiJoin, WifiForget };
uint32_t permissionFor(Op op);  // ARC_PERM_*

class AppBridge {
 public:
  struct Env {
    uint32_t (*millis)() = nullptr;
    void (*pause)() = nullptr;    // the app's task waits a moment
    bool (*closing)() = nullptr;  // HOME: stop waiting
    uint32_t refresh_ms = 100;    // how old a snapshot the app keeps reading may get
    bool inline_service = false;  // the simulator has one task: the app's reads do the work
  };
  // What the app reads of the Store. The games stay shared: a snapshot is cheap to take.
  struct Store {
    launcher::StoreInfo info;  // without its games
    std::shared_ptr<const std::vector<launcher::StoreGame>> games;  // games only, no apps
    std::shared_ptr<const launcher::StoreGame> detail;
    int detail_status = 0;  // as ArcSystemApi::store_detail_status
    bool online = false;
  };

  explicit AppBridge(const Env &env) : env_(env) {}

  // ---- the kernel's main task
  void open(launcher::LauncherHost &host, uint32_t permissions);
  void service();
  void close();  // after the app's task is gone: does what is still queued, frees the snapshots

  // ---- the app's task
  bool allowed(uint32_t permission) const { return (permissions_ & permission) == permission; }
  // False = no permission, or the app is closing and the queue is full.
  bool post(Op op, const std::string &text = "", const std::string &secret = "", uint32_t number = 0);
  ArcSystemState state();
  launcher::NetInfo net();
  Store store();

 private:
  static constexpr size_t kQueue = 8;
  struct Request {
    Op op = Op::StorePage;
    uint32_t number = 0;
    std::string text, secret;
  };
  // One kind of snapshot: read by the app, refreshed only while the app reads it.
  struct Fresh {
    bool wanted = false, ready = false;
    uint32_t served = 0;  // requests done when it was taken
    uint32_t at = 0;
  };
  void run(Request &request);
  void publishState();
  void publishNet();
  void publishStore();
  bool due(const Fresh &f, uint32_t now) const;
  void await(std::unique_lock<std::mutex> &lock, Fresh &f);

  Env env_;
  launcher::LauncherHost *host_ = nullptr;  // main task only
  uint32_t permissions_ = 0;                // fixed while the app runs

  std::mutex mutex_;  // everything below
  std::array<Request, kQueue> queue_;
  size_t head_ = 0, count_ = 0;
  uint32_t posted_ = 0, served_ = 0;
  ArcSystemState state_ = {};
  uint32_t state_at_ = 0;
  Fresh net_fresh_, store_fresh_;
  launcher::NetInfo net_;
  Store store_;
  bool detail_asked_ = false;
};

}  // namespace arclet::sysapp
