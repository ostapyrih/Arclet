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
std::mutex profile_lock;
uint64_t sample_start = 0;
uint32_t previous_frames = 0;

void report(uint64_t now) {
  const uint32_t total = frames.load();
  const uint32_t count = total - previous_frames;
  const uint64_t us = std::max<uint64_t>(1, now - sample_start);
  const auto ram = hal::memInfo();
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

void pollProfile() {
  if (!profiling()) return;
  std::lock_guard<std::mutex> lock(profile_lock);
  const uint64_t now = hal::micros64();
  if (active && now - sample_start >= 1000000) report(now);
}

bool command(int c) {
  if (!hal::consoleEnabled() || (c != 'P' && c != 'O' && c != 'S')) return false;
  const auto *display = board().display;
  if (!display) {
    hal::log("[dev] no display\n");
    return true;
  }
  if (c == 'S') {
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
