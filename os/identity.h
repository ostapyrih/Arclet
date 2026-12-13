#pragma once
#include <stdint.h>
#include <string>

namespace arclet::identity {
// Private to the launcher. Session and installation keys never cross this boundary.
enum class Op { Register, Login, Recover, Start, Poll, Finish, Me, Logout, Sync, Pending, Accept, Reject, Package };
struct Request {
  Op op;
  std::string nick, password, email, recovery, ticket;
  uint64_t job = 0, available = 0;
  std::string games, firmware, outcome, detail, game;
  explicit Request(Op operation) : op(operation) {}
};
struct Reply {
  uint64_t job = 0;
  std::string game, operation, requester;
  int status = 0;
  bool owner = false;
  std::string nick, recovery, code, ticket;
};
}  // namespace arclet::identity
