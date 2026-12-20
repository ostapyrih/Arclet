// Exercise startup scheduling and the actual Settings update request, no network.
#include "kernel/network.cpp"
#include <cassert>
#include <cstdio>

namespace arclet::hal {
bool semTake(Sem *, uint32_t) { return true; }
void semGive(Sem *) {}
void log(const char *, ...) {}
}

int main() {
  using namespace arclet::network;
  assert(g_initial_sync == InitialSync::Catalog);
  assert(!takeInitialUpdate()); // Before network time/catalog, never start OTA.
  scheduleAfterInitialCatalog();
#if defined(ARCLET_STUDIO_S3)
  assert(g_initial_sync == InitialSync::Done);
  for (int tick = 0; tick < 100; ++tick) assert(!takeInitialUpdate());
#else
  assert(g_initial_sync == InitialSync::Update);
  assert(takeInitialUpdate());
  assert(!takeInitialUpdate()); // Same one-shot boot check on a real board.
#endif
  assert(!g_want_check);
  checkUpdate(); // Settings > Updates still explicitly queues the signed check.
  assert(g_want_check);
  assert(status().update == Update::Checking);
  puts("PASS Store startup policy and Settings OTA request");
}
