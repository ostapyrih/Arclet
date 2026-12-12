#include "kernel/diagnostics.h"

#include <algorithm>
#include <atomic>

#include "boards/board.h"

namespace arclet::diagnostics {
namespace {
std::atomic<bool> requested{false};
}

bool command(int c) {
  if (!hal::consoleEnabled() || (c != 'P' && c != 'S')) return false;
  const auto *display = board().display;
  if (!display) {
    hal::log("[dev] no display\n");
    return true;
  }
  if (c == 'S') {
    requested = true;
    return true;
  }
  static bool measuring = false;
  static uint32_t first_frame;
  static uint64_t start;
  const auto stats = display->stats();
  const uint64_t now = hal::micros64();
  if (!measuring) {
    first_frame = stats.frames_sent;
    start = now;
    hal::log("[profile] started\n");
  } else {
    const uint32_t frames = stats.frames_sent - first_frame;
    const uint64_t us = std::max<uint64_t>(1, now - start);
    const auto ram = hal::memInfo();
    hal::log("[profile] frames=%u elapsed_ms=%llu fps_x100=%llu mean_frame_us=%llu last_display_us=%u "
             "free_ram=%u largest_block=%u\n", unsigned(frames), (unsigned long long)(us / 1000),
             (unsigned long long)(frames * 100000000ULL / us), (unsigned long long)(frames ? us / frames : 0),
             unsigned(stats.last_send_us), unsigned(ram.data_free), unsigned(ram.data_largest));
  }
  measuring = !measuring;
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
