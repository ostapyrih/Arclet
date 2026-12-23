#pragma once
#include <arclet/database_abi.h>
#include <arclet/files_abi.h>
#include <arclet/local.h>

#include "engine/service_ops.h"
#include <memory>
#include <cstdio>
#include <string_view>

namespace arclet::cloud_database {
enum class InstalledRealm { None, Development, Production };
inline InstalledRealm installedRealm(std::string_view signer, std::string_view certificate, bool localDeveloperLaunch) {
  if (!signer.empty() && certificate == "store") return InstalledRealm::Production;
  if (localDeveloperLaunch && certificate.empty() && (signer.empty() || signer == "dev")) return InstalledRealm::Development;
  return InstalledRealm::None;
}

// Trusted kernel state, never serialized through ArcLocal or supplied by a game.
struct Scope {
  char game[28]{};
  uint8_t digest[64]{};
  uint32_t version = 0;
  uint64_t job = 0, deadlineUs = 0;
  int slot = -1;
  bool allowDatabase = false, allowFiles = false;
  bool developer = false;  // kernel classification, not a game manifest option
  bool studio = false;  // explicit USB Cloud Data launch only
  bool active() const { return slot >= 0 && game[0] && version; }
};

inline bool labelChar(unsigned char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
         (c >= '0' && c <= '9') || c == '_' || c == '-';
}

inline bool label(std::string_view s) {
  if (s.empty() || s.size() > ARC_DATABASE_KEY_MAX) return false;
  for (auto c : s) if (!labelChar(c)) return false;
  return true;
}

inline bool hex(std::string_view s, size_t width) {
  if (s.size() != width) return false;
  for (auto c : s)
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
  return true;
}

inline bool credential(std::string_view s) {
  return s.substr(0, 4) == "cd1." && hex(s.substr(4), 64);
}

inline bool unsignedValue(std::string_view s, uint64_t &out, uint64_t max) {
  if (s.empty() || (s.size() > 1 && s.front() == '0') || s.size() > 20) return false;
  out = 0;
  for (char c : s) {
    if (c < '0' || c > '9') return false;
    const auto d = unsigned(c - '0');
    if (d > max || out > (max - d) / 10) return false;
    out = out * 10 + d;
  }
  return true;
}

constexpr uint32_t kFileLimit = 8u << 20;
inline uint32_t payloadSize(const ArcDatabaseRequest &r) {
  return r.length | (r.reserved ? uint32_t(r.reserved - 1) << 16 : 0u);
}
inline uint32_t receivedSize(const ArcDatabaseResult &r) {
  return r.length | (uint32_t(r.reserved) << 16);
}
struct CloseStage {
  void (*cleanup)() = nullptr;
  void operator()(FILE *f) const {
    fclose(f);
    if (cleanup) cleanup();
  }
};
using Stage = std::unique_ptr<FILE, CloseStage>;
using OpenStage = Stage (*)(uint32_t bytes);
using Bytes = std::unique_ptr<char[]>;
struct Work {
  Scope scope{};
  ArcDatabaseRequest request{};
  uint32_t generation = 0, launch = 0;
  Bytes payload{};
  Stage stage{};
  OpenStage open = nullptr;
  bool files = false;
};

// Called while holding the existing Network state mutex. Transfers ownership
// of one bounded 4 KiB buffer to the worker. Cancellation never allocates a
// second buffer or waits for any socket, even while the worker is in TLS.
class Queue {
 public:
  bool active() const { return scope_.active(); }
  bool available(bool files) const { return active() && (files ? scope_.allowFiles : scope_.allowDatabase); }
  uint32_t launch() const { return launch_; }
  bool validAt(uint64_t nowUs) const { return active() && (!scope_.deadlineUs || nowUs < scope_.deadlineUs); }
  bool current(const Work &work) const;
  bool scopedOnly() const { return scope_.active() && scope_.job != 0; }
  void start(const Scope &scope, OpenStage open = nullptr);
  void stop();
  int32_t call(int32_t operation, uint32_t arg, ArcLocal &msg, bool online);
  bool waiting() const { return phase_ == Phase::Queued; }  // for the network task
  bool take(Work &work);
  bool preflight();
  bool tracing() const { return scope_.studio && scope_.developer && active(); }
  void finish(Work &work, int32_t status, ArcDatabaseResult response);
 private:
  enum class Phase : uint8_t { Idle, Writing, Queued, Busy, Done, Reading, Draining };
  Scope scope_{};
  uint32_t generation_ = 0, launch_ = 0;
  Phase phase_ = Phase::Idle;
  uint32_t offset_ = 0;
  int32_t status_ = 0;
  ArcDatabaseRequest request_{};
  ArcDatabaseResult result_{};
  Bytes payload_{};
  OpenStage open_ = nullptr;
  Stage stage_{};
  bool files_ = false;
  int32_t begin(ArcLocal &msg, bool online, bool files);
  void cancel();
};
}
