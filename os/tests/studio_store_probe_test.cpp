// Simulate a genuinely blocked background request and invoke the real Store
// mailbox and status worker without Apple CI or external networking.
#include "kernel/network.cpp"
#include <cassert>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace arclet::hal {
struct Sem { std::mutex m; };
bool semTake(Sem *s, uint32_t) { s->m.lock(); return true; }
void semGive(Sem *s) { s->m.unlock(); }
uint32_t millis() { return 100; }
void log(const char *, ...) {}
}
int main() {
  using namespace arclet;
  using namespace arclet::network;
  hal::Sem state, worker;
  g_lock = &state;
  g_step_lock = &worker;
  g_status_worker = true;
  pollStudioService(100);
  std::mutex gate;
  std::condition_variable cv;
  bool entered = false, release = false;
  auto delayed = [&](const char *url, hal::net::Sink sink, void *ctx) {
    assert(std::string_view(url) == ARCLET_NETWORK_URL "/api/v1/status");
    std::unique_lock<std::mutex> l(gate);
    entered = true;
    cv.notify_one();
    cv.wait(l, [&] { return release; });
    constexpr std::string_view reply = R"({"protocol":1,"ready":true})";
    assert(sink(ctx, reinterpret_cast<const uint8_t *>(reply.data()), reply.size()));
    return 200;
  };
  std::thread probe([&]{ assert(runStudioStatusProbe(delayed)); });
  {
    std::unique_lock<std::mutex> l(gate);
    cv.wait(l, [&] { return entered; });
  }
  storeInstall("store"); // Cannot acquire this lock if status holds it over HTTPS.
  assert(status().job == Job::Downloading && g_want_game == "store");
  assert(worker.m.try_lock()); // The foreground network step can run immediately.
  worker.m.unlock();
  {
    Locked l;
    g_status_probe.invalidate();
    g_status_probe.invalidate(); // Forget/pause can't permit an overlapping probe.
    assert(!g_status_probe.request());
    assert(!serviceAvailable());
    assert(g_want_game == "store");
  }
  {
    std::lock_guard<std::mutex> l(gate);
    release = true;
  }
  cv.notify_one();
  probe.join();
  {
    Locked l;
    bool available = true;
    assert(!g_status_probe.receive(available)); // Old result can't resurrect availability.
    g_want_game.clear();
  }
  pollStudioService(10100);
  assert(runStudioStatusProbe(delayed));
  pollStudioService(10101);
  assert(serviceAvailable());
  puts("PASS blocked status I/O leaves Store queued on a free worker; stale response rejected");
}
