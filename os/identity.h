#pragma once
#include <string>

namespace arclet::identity {
// Private to the launcher. Session and installation keys never cross this boundary.
enum class Op { Register, Login, Recover, Start, Poll, Finish, Me, Logout };
struct Request {
  Op op;
  std::string nick, password, email, recovery, ticket;
  explicit Request(Op operation) : op(operation) {}
};
struct Reply {
  int status = 0;
  bool owner = false;
  std::string nick, recovery, code, ticket;
};
}  // namespace arclet::identity
