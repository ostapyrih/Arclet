// Wi-Fi, network scan, time and HTTP(S) downloads (spec 7.3, 8.1). The kernel keeps
// the saved network and decides when the radio is on; the port does the radio work.
// The network task owns Wi-Fi. While paused, the runner may start and stop
// ESP-NOW and the game task may exchange datagrams via the SDK.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include <string>
#include <vector>

namespace arclet::cloud_database { struct Request; struct Response; }

namespace arclet::hal::net {

cloud_database::Response cloudDatabaseHttp(const cloud_database::Request &, char *, size_t,
                                          bool (*stillActive)(void *), void *ctx);

enum class State : uint8_t { Off, Connecting, Connected, Failed };

// A manual first join may use the result of a recent scan; automatic joins never use it.
void connect(const char *ssid, const char *pass, bool use_recent_scan = false);
void stop();                                       // radio off, its RAM freed
State state();
State poll();  // network worker only: state(), and retries a join that failed
bool localBegin();
void localEnd();
bool localSend(const void *, int);
int localReceive(void *, int);
std::string ip();
int rssi();  // dBm while connected

// Networks in range, strongest first (blocks for a few seconds; turns the radio on).
struct Seen {
  std::string ssid;
  int rssi;   // dBm
  bool open;  // no password
};
std::vector<Seen> scan();

// System clock set by SNTP.
void timeSync();
// The same from the Date header of our own server over HTTPS, for networks that let no SNTP
// through. Network task only; waits up to 8 s. A clock that is already set stays as it is.
bool timeFromServer(const char *url);
bool timeValid();
int64_t unixTime();
int64_t unixTimeMillis();  // UTC milliseconds since 1970, or 0 before sync

// HTTP(S) GET, streamed: `sink` gets the body in pieces and returns false to stop.
// HTTPS checks the server with the built-in CA bundle. Follows redirects.
// Returns the HTTP status (200...), or a negative number on a network error.
using Sink = bool (*)(void *ctx, const uint8_t *data, size_t len);
int httpGet(const char *url, Sink sink, void *ctx, int32_t *content_length = nullptr, bool probe = false);

struct GetRequest {
  const char *url;
  Sink sink;
  void *ctx;
};
struct GetPairStatus {
  int first;
  int second;  // 0 if the first request failed and the second was skipped
};
// Fetch two exact resources in order, without redirects; reuse the connection where possible.
GetPairStatus httpGetPair(const GetRequest &first, const GetRequest &second);

// Arclet Network: postJson and postStream share one client. Its TLS session lets a
// new connection skip the key exchange and the certificate chain, and its connection stays
// open while requests follow each other. Only the network task calls these.
int postJson(const char *url, const std::string &body, std::string &response, size_t responseLimit = 0);
// Why Arclet Network gave no HTTP status. Negative; also -(0x80xx) = an ESP-TLS error and
// -(0x10000 + code) = an mbedTLS one. The system screens show it (os/system/ask.cpp).
enum ApiFailure { kApiNone = 0, kApiNoTime = -1, kApiNoDevice = -2, kApiNoMemory = -3, kApiNoReply = -4, kApiBadReply = -5 };
inline int apiFailure = kApiNone;  // of the last post
// Only the unauthenticated readiness probe and automatic update manifests are preemptible.
constexpr int kYieldToForeground = -100;
int backgroundGet(const char *url, Sink sink, void *ctx, bool (*preempt)(), bool follow);
void apiRelease();  // closes the connection and keeps the session; stop() calls it

// Authenticated POST with a pull reader for packages too large for RAM.
using Reader = bool (*)(void *, uint8_t *, size_t);
using Receive = int (*)(void *, uint32_t, Reader, void *);
int postStream(const char *url, const std::string &body, Receive receive, void *ctx);

}  // namespace arclet::hal::net
