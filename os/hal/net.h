// Wi-Fi, network scan, time and HTTP(S) downloads (spec 7.3, 8.1). The kernel keeps
// the saved network and decides when the radio is on; the port does the radio work.
// Every call is made from one kernel task (the network task), never from a game.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include <string>
#include <vector>

namespace arclet::hal::net {

enum class State : uint8_t { Off, Connecting, Connected, Failed };

void connect(const char *ssid, const char *pass);  // starts joining, returns at once
void stop();                                       // radio off, its RAM freed
State state();
std::string ip();
int rssi();  // dBm while connected

// Networks in range, strongest first (blocks for a few seconds; turns the radio on).
struct Seen {
  std::string ssid;
  int rssi;   // dBm
  bool open;  // no password
};
std::vector<Seen> scan();

// Time from SNTP, needed for TLS certificate dates.
void timeSync();
bool timeValid();
int64_t unixTime();

// HTTP(S) GET, streamed: `sink` gets the body in pieces and returns false to stop.
// HTTPS checks the server with the built-in CA bundle. Follows redirects.
// Returns the HTTP status (200...), or a negative number on a network error.
int postJson(const char *url, const std::string &body, std::string &response);
using Sink = bool (*)(void *ctx, const uint8_t *data, size_t len);
int httpGet(const char *url, Sink sink, void *ctx, int32_t *content_length = nullptr, bool probe = false);

// One short-lived LAN listener for the library dashboard. All calls (including
// its callbacks) are made by the launcher task. A request body is streamed.
struct LocalRequest {
  const char *path;
  const char *origin;  // empty if not sent
  bool post;
  uint32_t size;
  bool (*read)(void *ctx, uint8_t *data, size_t size);
  void (*reply)(void *ctx, const char *status, const char *type, const char *data, size_t size);
  void *ctx;
};
using LocalHandler = void (*)(const LocalRequest &);
bool localStart(const char *address);
void localPoll(LocalHandler handler);
void localStop();

}  // namespace arclet::hal::net
