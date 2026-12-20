// Drive the same public APIs as the launcher and installed Store while the
// worker is waiting on /status. The probe transport injects a UI action after
// it has started; the scheduler and shared queue are the production code.
#include "kernel/network.cpp"
#include <cassert>
#include <cstdio>

using namespace arclet;
static int scenario, polls;
static bool healthy;
namespace arclet::hal {
bool semTake(Sem *,uint32_t){return true;}
void semGive(Sem *){}
namespace net {
int backgroundGet(const char *url, Sink sink,void *ctx,bool (*yield)(),bool follow) {
  assert(!follow && std::string(url)==ARCLET_NETWORK_URL "/api/v1/status");
  ++polls;
  assert(!yield());
  switch(scenario) {
    case 1: network::storePage(1); break;
    case 2: network::storeRefresh(); break;
    case 3: network::storeDetail("game"); break;
    case 4: network::storeRemoteDetail("game"); break;
    case 5: network::storeInstall("store"); break;
    default: {
      if (!healthy) return 503;
      const std::string response=R"({"protocol":1,"ready":true})";
      return sink(ctx,reinterpret_cast<const uint8_t*>(response.data()),response.size()) ? 200 : -1;
    }
  }
  assert(yield());
  return kYieldToForeground;
}
}
}
int main() {
  using namespace network;
  Service status;
  healthy=true;
  assert(status.poll(0,backgroundMustYield) && status.ready());
  for(scenario=1;scenario<=5;++scenario) {
    assert(!status.poll(60000,backgroundMustYield));
    assert(status.ready()); // cancellation is not a service outage
    assert(backgroundMustYield());
    if(scenario==5) {
      assert(g_want_game=="store" && g_st.job==Job::Downloading);
      g_want_game.clear();
    }
    storePage(0); storeDetail(""); storeRemoteDetail("");
    assert(!backgroundMustYield());
  }
  scenario=0; healthy=false;
  assert(status.poll(60000,backgroundMustYield) && !status.ready());
  assert(!status.poll(60001,backgroundMustYield)); // actual outage still backs off
  assert(polls==7);
  puts("ok   real Store page/refresh/detail/remote/install entries preempt in-flight readiness; retry and real outage distinguished");
}
