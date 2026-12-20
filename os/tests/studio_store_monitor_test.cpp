// Host-only fixture for the diagnostic sampler, not a network or TLS substitute.
#include "../kernel/network.cpp"
#include <cassert>
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <string>
#include <vector>

namespace arclet::hal {
uint32_t traceClock = 0;
std::vector<std::string> traceLines;
uint32_t millis() { return traceClock; }
bool semTake(Sem *, uint32_t) { return true; }
void semGive(Sem *) {}
void log(const char *fmt, ...) {
  char buf[192];
  va_list args;
  va_start(args, fmt);
  vsnprintf(buf, sizeof buf, fmt, args);
  va_end(args);
  traceLines.emplace_back(buf);
}
}

int main() {
  arclet::netdiag::TraceGate trace;
  assert(trace.sample(10, 1));
  assert(!trace.sample(11, 1));
  assert(trace.sample(12, 2));  // reason transitions bypass the same-stage delay
  assert(!trace.sample(1011, 2));
  assert(trace.sample(1012, 2));
  trace.clear();
  assert(trace.sample(UINT32_MAX - 100, 2));
  assert(!trace.sample(20, 2));  // wraps without an early event
  assert(trace.sample(900, 2)); // now 1001 ms after the sample
  trace.clear();
  assert(trace.sample(901, 2));

  using namespace arclet;
  network::storeInstall("another-game");
  assert(hal::traceLines.empty());
  hal::traceClock = 100;
  network::storeInstall("store", volumes::Destination::SD);
  assert(network::g_game_destination == volumes::Destination::SD);
  assert(hal::traceLines.size() == 1);
  assert(hal::traceLines.back() == "[netdiag] service=system_store stage=accepted elapsed_ms=0 status=0\n");
  assert(network::status().job == network::Job::Downloading);
  assert(network::status().job_progress == 0);
  hal::traceClock = 110;
  network::noteInstallBlock(network::InstallBlock::Seat);
  assert(hal::traceLines.size() == 2);
  assert(hal::traceLines.back() == "[netdiag] service=system_store stage=blocked elapsed_ms=10 status=4\n");
  hal::traceClock = 120;
  network::noteInstallBlock(network::InstallBlock::Seat);
  assert(hal::traceLines.size() == 2);
  network::noteInstallBlock(network::InstallBlock::Identity);
  assert(hal::traceLines.back() == "[netdiag] service=system_store stage=blocked elapsed_ms=20 status=5\n");
  assert(hal::traceLines.size() == 3);
}
