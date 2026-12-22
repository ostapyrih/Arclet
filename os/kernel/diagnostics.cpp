#include "kernel/diagnostics.h"

#include <algorithm>
#include <atomic>
#include <mutex>

#include "boards/board.h"

namespace arclet::diagnostics {
namespace {
std::atomic<bool> requested{false};
std::atomic<bool> active{false};
std::atomic<uint32_t> session{0};
std::atomic<uint32_t> frames{0}, display_us{0};
std::atomic<uint32_t> waited_us{0}, work_start{0}, longest_work{0};
GameUse (*game_use)() = nullptr;  // set and called by the loop task only
std::mutex profile_lock;
uint64_t sample_start = 0;
uint32_t previous_frames = 0;

void report(uint64_t now) {
  const uint32_t total = frames.load();
  const uint32_t count = total - previous_frames;
  const uint64_t us = std::max<uint64_t>(1, now - sample_start);
  const auto ram = hal::memInfo();
  if (game_use) {
    const auto use = game_use();
    const uint32_t waited = waited_us.exchange(0), open = hal::micros() - work_start.load();
    hal::log("[profile] game busy_us=%llu longest_us=%u stack_free=%u heap_used=%u heap_peak=%u heap_limit=%u\n",
             (unsigned long long)(us > waited ? us - waited : 0), unsigned(std::max(longest_work.exchange(0), open)),
             unsigned(use.stack_free), unsigned(use.heap_used), unsigned(use.heap_peak), unsigned(use.heap_limit));
  }
  hal::log("[profile] frames=%u elapsed_ms=%llu fps_x100=%llu mean_frame_us=%llu last_display_us=%u "
           "free_ram=%u largest_block=%u\n", unsigned(count), (unsigned long long)(us / 1000),
           (unsigned long long)(count * 100000000ULL / us), (unsigned long long)(count ? us / count : 0),
           unsigned(count ? display_us.load() : 0), unsigned(ram.data_free), unsigned(ram.data_largest));
  previous_frames = total;
  sample_start = now;
#ifdef ESP_PLATFORM
  hal::profileTasksReport();
#endif
}
}

bool profiling() { return active.load(std::memory_order_relaxed); }
uint32_t profileSession() { return active.load() ? session.load() : 0; }

void frameRendered(uint32_t start_us) {
  display_us = hal::micros() - start_us;
  frames++;
}

void gameDelay(uint32_t ms) {
  if (!profiling()) return hal::delayMs(ms);
  const uint32_t from = hal::micros(), work = from - work_start.load();
  if (work > longest_work.load()) longest_work = work;
  hal::delayMs(ms);
  const uint32_t now = hal::micros();
  waited_us += now - from;
  work_start = now;
}

void watchGame(GameUse (*use)()) {
  game_use = use;
  waited_us = longest_work = 0;
  work_start = hal::micros();
}

void pollProfile() {
  if (!profiling()) return;
  std::lock_guard<std::mutex> lock(profile_lock);
  const uint64_t now = hal::micros64();
  if (active && now - sample_start >= 1000000) report(now);
}

bool command(int c) {
  if (!hal::consoleEnabled() || (c != 'P' && c != 'O' && c != 'S')) return false;
  if (c == 'S') {
    if (!board().display) {
      hal::log("[dev] no display\n");
      return true;
    }
    requested = true;
    return true;
  }
  std::lock_guard<std::mutex> lock(profile_lock);
  if (c == 'P') {
    if (!active) {
#ifdef ESP_PLATFORM
      hal::profileTasksBegin();
#endif
      previous_frames = frames.load();
      sample_start = hal::micros64();
      waited_us = longest_work = 0;
      work_start = hal::micros();
      if (++session == 0) ++session;
      active = true;
    }
    hal::log("[profile] started\n");
  } else {
    if (active.exchange(false)) report(hal::micros64());
#ifdef ESP_PLATFORM
    hal::profileTasksEnd();
#endif
    hal::log("[profile] stopped\n");
  }
  return true;
}

bool beginCapture(int w, int h, const char *format) {
  if (!requested.load(std::memory_order_relaxed) || !requested.exchange(false)) return false;
  hal::log("[shot] begin %d %d %s\n", w, h, format);
  return true;
}
void captureBytes(const uint8_t *bytes, size_t size) {
  constexpr char digits[] = "0123456789abcdef";
  char line[129];
  while (size) {
    const size_t n = std::min<size_t>(size, 64);
    for (size_t i = 0; i < n; i++) {
      line[2 * i] = digits[bytes[i] >> 4];
      line[2 * i + 1] = digits[bytes[i] & 15];
    }
    line[2 * n] = 0;
    hal::log("[shot] %s\n", line);
    bytes += n;
    size -= n;
  }
}
void endCapture() { hal::log("[shot] end\n"); }
}  // namespace arclet::diagnostics
