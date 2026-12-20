#pragma once
#include <stdint.h>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include "achievement.h"

namespace arclet::identity {
inline constexpr uint32_t kCloudChunkBytes = 4096;
// Private to the launcher. Session and installation keys never cross this boundary.
enum class Op { Register, Login, Recover, Start, Poll, Finish, Me, Logout, Sync, Pending, Accept, Reject, Package, Social, Links, Detach, Lobby, ConsoleName, AwardArt };
struct PlayReport {
  std::string game, scope, session;
  uint32_t version = 0;
  uint16_t minutes = 0;
};
struct Request {
  uint8_t sessionLimit = 0, sessionFlags = 0;
  Op op;
  std::string code, operation;
  uint32_t version = 0;
  Achievement award;
  std::shared_ptr<const PlayReport> play;
  std::vector<uint8_t> javaIcon;  // local only: from the matched import command
  std::string nick, password, email, recovery, ticket;
  uint64_t job = 0, available = 0;
  std::string games, firmware, outcome, detail, game;
  std::string board;  // Optional virtual board identity, not authorization.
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
  int status = 0;
  bool owner = false;
  std::string nick, recovery, code, ticket, matchHost;
  std::string playScope, playAck;
  std::shared_ptr<const TestCommand> test;
  std::vector<uint8_t> javaIcon;
};
}  // namespace arclet::identity
