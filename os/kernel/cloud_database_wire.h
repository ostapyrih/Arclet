#pragma once
#include "kernel/cloud_database.h"
#include <string_view>

namespace arclet::cloud_database {
enum class Method { Get, Put, Delete, Launch, GameService };
struct Request {
  Method method = Method::Get;
  std::string_view path, bearer, body;
  uint64_t revision = 0;
  uint32_t schema = 0;
  bool files = false;
  Work *stream = nullptr;
};
struct Response {
  int32_t status = ARC_DATABASE_PROTOCOL;
  uint64_t revision = 0;
  uint32_t schema = 0;
  uint32_t length = 0;
};
struct Transport {
  // One fixed first-party TLS origin, with no redirects or ambient credentials.
  Response (*send)(void *, const Request &, char *, size_t);
  bool (*current)(void *);
  uint64_t (*now)(void *);  // monotonic microseconds
  void *ctx;
};
struct Lease {
  uint64_t expiresUs = 0;
  uint32_t launch = 0;
  char token[69]{};
  bool files = false;
  void clear();
};
Response transact(Work &, std::string_view installation, std::string_view deviceSession,
                  Lease &, const Transport &);
}
