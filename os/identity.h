#pragma once
#include <stdint.h>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include "achievement.h"
#include "storage_types.h"
#include "kernel/import_registry.h"

namespace arclet::identity {
inline constexpr uint32_t kCloudChunkBytes = 4096;
// Private to the launcher. Session and installation keys never cross this boundary.
enum class Op { Register, Login, Recover, Start, Poll, Finish, Me, Logout, Sync, Pending, Accept, Reject, Package, Social, Links, Detach, Lobby, ConsoleName, AwardArt, Reset };
struct PlayReport {
  std::string game, scope, session;
  uint32_t version = 0;
  uint16_t minutes = 0;
};
struct StorageVolume {
  enum class State : uint8_t { Unavailable, Mounted, NeedsFormat, Unknown };
  State state = State::Unknown;
  uint64_t total = 0, free = 0;
};
struct Request {
  uint8_t sessionLimit = 0, sessionFlags = 0;
  Op op;
  std::string code, operation;
  uint32_t version = 0;
  Achievement award;
  std::shared_ptr<const PlayReport> play;
  volumes::Destination destination = volumes::Destination::DeviceDefault;
  uint32_t packageBytes = 0;
  imported::Runtime importRuntime = imported::Runtime::Unknown;  // local only
  std::vector<uint8_t> importIcon;
  std::string nick, password, email, recovery, ticket;
  uint64_t job = 0, available = 0;
  bool hasStorage = false;
  StorageVolume internalStorage, sdStorage;
  std::string games, firmware, outcome, detail, game;
  std::string board;  // Optional virtual board identity, not authorization.
  std::string target;  // Which build of a release this console runs: "esp32" or "esp32s3".
  std::vector<std::pair<std::string, std::string>> titles;
  std::string action, text;
  uint64_t cursor = 0;
  explicit Request(Op operation) : op(operation) {}
  void wipe() {  // what must not stay behind in freed memory
    for (auto *secret : {&password, &recovery, &email, &ticket})
      for (volatile char *p = secret->data(), *end = p + secret->size(); p != end; ++p) *p = 0;
  }
};
struct SocialItem {
  int online = 0;
  uint64_t id = 0;
  int unread = 0;
  std::string nick, state, status, avatar, game, text, at;
};
// Populated only by an authenticated test command. Keep the 360-byte wire
// permit and its monotonic clock anchor off ordinary identity replies.
struct TestCommand {
  std::string permit;
  uint64_t serverTime, requestedUs;
};
struct Reply {
  bool canCreate = false;
  int capacity = 0;
  bool host = false, started = false;
  uint32_t version = 0;
  Achievement award;
  std::vector<SocialItem> items;
  uint64_t next = 0;
  int unread = 0;
  uint64_t job = 0;
  std::string game, operation, requester, value;
  int status = 0;   // HTTP; 0 = no answer
  int failure = 0;  // then why: ApiFailure in hal/net.h
  bool owner = false;
  std::string nick, recovery, code, ticket, matchHost;
  std::string playScope, playAck;
  std::shared_ptr<const TestCommand> test;
  volumes::Destination destination = volumes::Destination::DeviceDefault;
  uint32_t packageBytes = 0;
  imported::Runtime importRuntime = imported::Runtime::Unknown;
  std::vector<uint8_t> importIcon;
};
}  // namespace arclet::identity
