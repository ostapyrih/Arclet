#pragma once

#include <stdint.h>
#include <string_view>

#include "hal/hal.h"

namespace arclet::netdiag {

// Guest-monotonic, wrap-safe rate limiter. Repeated state is emitted no more
// than once a second; changes are emitted immediately.
class TraceGate {
 public:
  bool sample(uint32_t now, int code, uint32_t interval = 1000) {
    if (seen_ && code_ == code && now - last_ < interval) return false;
    seen_ = true;
    code_ = code;
    last_ = now;
    return true;
  }
  void clear() { seen_ = false; }

 private:
  bool seen_ = false;
  int code_ = 0;
  uint32_t last_ = 0;
};

inline bool systemStore(std::string_view id) {
#if defined(ARCLET_STUDIO_S3)
  return id == "store";
#else
  (void)id;
  return false;
#endif
}

// Call with fixed source literals only. Never log URLs, addresses, headers,
// credentials or user values to this UART channel.
inline uint32_t start() {
#if defined(ARCLET_STUDIO_S3)
  return hal::millis();
#else
  return 0;
#endif
}

inline void event(const char *service, const char *stage, uint32_t elapsed, int status = 0) {
#if defined(ARCLET_STUDIO_S3)
  hal::log("[netdiag] service=%s stage=%s elapsed_ms=%u status=%d\n",
           service, stage, unsigned(elapsed), status);
#else
  (void)service; (void)stage; (void)elapsed; (void)status;
#endif
}

inline void end(const char *service, const char *stage, uint32_t began, int status = 0) {
  event(service, stage, start() - began, status);
}

}  // namespace arclet::netdiag
