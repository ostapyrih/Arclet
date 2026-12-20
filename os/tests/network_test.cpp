#include <cassert>
#include <arclet/arclet.h>
#include "kernel/arclet_network.h"
static int code, calls, state = ARC_NET_ONLINE;
static std::string body;
static ArcCaps caps{};
static ArcSys api{};
const ArcSys *arc_sys = &api;
static bool keepRunning() { return false; }
namespace arclet::hal::net {
int backgroundGet(const char *url, Sink sink, void *ctx,bool (*yield)(),bool follow) {
  assert(!follow && !yield());
  assert(std::string(url) == ARCLET_NETWORK_URL "/api/v1/status");
  ++calls;
  for (uint8_t c : body) if (!sink(ctx, &c, 1)) return -4;
  return code;
}
}
int main() {
  static ArcNetApi net{};
  net.status = [] { return state; };
  static ArcCoreApi core{};
  core.caps = []() -> const ArcCaps * { return &caps; };
  api.net = &net;
  api.core = &core;
  assert(arc::networkStatus() == ARC_NETWORK_UNAVAILABLE);
  caps.services |= ARC_SERVICE_ARCLET_NETWORK;
  assert(arc::networkStatus() == ARC_NET_ONLINE);
  state = ARC_NET_DENIED;
  assert(arc::networkStatus() == ARC_NET_DENIED);
  arclet::network::Service s;
  code = 200;
  for (auto bad : {"", "{}", R"({"protocol":2,"ready":true})", R"({"protocol":1,"ready":true}x)"}) {
    s.disconnect();
    body = bad;
    s.poll(0, keepRunning);
    assert(!s.ready());
  }
  body = R"({"protocol":1,"ready":true})";
  for (int failure : {-1, 302, 503}) {
    s.disconnect();
    code = failure;
    s.poll(0, keepRunning);
    assert(!s.ready());
  }
  int previous = calls;
  code = 200;
  s.poll(10, keepRunning);
  assert(previous == calls);
  s.poll(120000, keepRunning);
  assert(s.ready());
  previous = calls;
  s.suspend();
  assert(!s.ready());
  s.resume(121000);
  assert(s.ready() && !s.poll(121000, keepRunning) && calls == previous);
  s.suspend();
  s.resume(180000);
  assert(!s.ready());
  assert(s.poll(180000, keepRunning) && s.ready() && calls == previous + 1);
  s.disconnect();
  assert(!s.ready());
  puts("ok   Arclet Network v1, legacy caps, outage, backoff and reconnect");
}
