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
  void disconnect() { available = last_ready = checked = false; interval = 5000; }
  void suspend() { available = false; }
  void resume(uint32_t now) { available = last_ready && now - last < interval; }
  bool due(uint32_t now) const { return !checked || now - last >= interval; }
  void start(uint32_t now) { last = now; checked = true; }
  void finish(bool ready) {
    available = last_ready = ready;
    interval = last_ready ? 60000 : interval >= 60000 ? 120000 : interval * 2;
  }
  template <class Get>
  static bool probe(Get get) {
    std::string_view reply = R"({"protocol":1,"ready":true})";
    auto sink = [](void *ctx, const uint8_t *bytes, size_t n) {
      auto &rest = *static_cast<std::string_view *>(ctx);
      if (n > rest.size() || memcmp(rest.data(), bytes, n)) return false;
      rest.remove_prefix(n);
      return true;
    };
    return get(ARCLET_NETWORK_URL "/api/v1/status", sink, &reply) == 200 && reply.empty();
  }
  bool poll(uint32_t now) {
    if (!due(now)) return false;
    start(now);
    finish(probe(hal::net::apiGet));
    return true;
  }
 private:
  std::atomic<bool> available{false};
  bool checked = false, last_ready = false;
  uint32_t last = 0, interval = 5000;
};
#if defined(ARCLET_STUDIO_S3)
// A one-request mailbox; callers hold the network state mutex, never across I/O.
class ServiceProbeMailbox {
 public:
  bool request() {
    if (state_ != Idle) return false;
    state_ = Queued;
    return true;
  }
  bool take() {
    if (state_ != Queued) return false;
    state_ = Running;
    return true;
  }
  void finish(bool ready) {
    if (state_ == Running) { ready_ = ready; state_ = Ready; }
    else if (state_ == Discard) state_ = Idle;
  }
  bool receive(bool &ready) {
    if (state_ != Ready) return false;
    ready = ready_;
    state_ = Idle;
    return true;
  }
  void invalidate() {
    state_ = (state_ == Running || state_ == Discard) ? Discard : Idle;
  }
 private:
  enum State { Idle, Queued, Running, Discard, Ready };
  State state_ = Idle;
  bool ready_ = false;
};
#endif
}  // namespace arclet::network
