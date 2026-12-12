#pragma once
#include <atomic>
#include <cstring>
#include <string_view>
#include "hal/net.h"

#ifndef ARCLET_NETWORK_URL
#define ARCLET_NETWORK_URL "https://arclet.ostapyrih.com"
#endif
namespace arclet::network {
static_assert(std::string_view(ARCLET_NETWORK_URL).substr(0,8) == "https://");

// The network worker is the sole writer. Games read a cached result without I/O.
class Service {
 public:
  bool ready() const { return available.load(); }
  void disconnect() { available = false; checked = false; interval = 5000; }
  void poll(uint32_t now) {
    if (checked && now - last < interval) return;
    last = now;
    checked = true;
    std::string_view reply = R"({"protocol":1,"ready":true})";
    auto sink = [](void *ctx, const uint8_t *bytes, size_t n) {
      auto &rest = *static_cast<std::string_view *>(ctx);
      if (n > rest.size() || memcmp(rest.data(), bytes, n)) return false;
      rest.remove_prefix(n);
      return true;
    };
    int code = hal::net::httpGet(ARCLET_NETWORK_URL "/api/v1/status", sink, &reply, nullptr, true);
    available = code == 200 && reply.empty();
    interval = available ? 60000 : interval >= 60000 ? 120000 : interval * 2;
  }
 private:
  std::atomic<bool> available{false};
  bool checked = false;
  uint32_t last = 0, interval = 5000;
};
}  // namespace arclet::network
