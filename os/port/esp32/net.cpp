// Wi-Fi, scan, SNTP and HTTP(S) on ESP32, on ESP-IDF directly (esp_wifi, esp_netif,
// esp_http_client): the Arduino WiFi library would link the soft-AP and DHCP server.
#include <esp_crt_bundle.h>
#include <esp_event.h>
#include <esp_http_client.h>
#if defined(ARCLET_STUDIO_S3)
#include <esp_tls_errors.h>
#endif
#include "kernel/netdiag.h"
#include <esp_timer.h>
#include <esp_netif.h>
#include <esp_sntp.h>
#include <esp_wifi.h>
#include <esp_now.h>
#include <freertos/FreeRTOS.h>
#ifdef ARCLET_STUDIO_QEMU
#include <esp_eth.h>
#include <esp_eth_mac_openeth.h>
#include <lwip/sockets.h>
#include <unistd.h>
#endif
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/time.h>
#include <time.h>

#include <algorithm>
#include <atomic>
#include <memory>
#include <new>

#include "hal/hal.h"
#include "hal/http_date.h"
#include "hal/net.h"
#include "port/esp32/api_client.h"

namespace arclet::hal::net {

namespace {
constexpr int64_t kMinValidUnixTime = 1700000000;
bool g_started = false;  // the driver is initialised and started
esp_netif_t *g_netif = nullptr;
#ifdef ARCLET_STUDIO_QEMU
bool g_join = false, g_connected = false, g_failed = false;
constexpr char kStudioNetwork[] = "Arclet Studio NAT";
esp_eth_handle_t ethernet = nullptr;
esp_eth_mac_t *mac = nullptr;
esp_eth_phy_t *phy = nullptr;
esp_eth_netif_glue_handle_t glue = nullptr;

bool openEthernet() {
  if (esp_netif_init() != ESP_OK) return false;
  const auto event = esp_event_loop_create_default();
  if (event != ESP_OK && event != ESP_ERR_INVALID_STATE) return false;
  eth_mac_config_t mc = ETH_MAC_DEFAULT_CONFIG();
  eth_phy_config_t pc = ETH_PHY_DEFAULT_CONFIG();
  pc.reset_gpio_num = -1;
  mac = esp_eth_mac_new_openeth(&mc);
  phy = esp_eth_phy_new_generic(&pc);
  if (!mac || !phy) return false;
  esp_eth_config_t config = ETH_DEFAULT_CONFIG(mac, phy);
  if (esp_eth_driver_install(&config, &ethernet) != ESP_OK) return false;
  esp_netif_config_t nc = ESP_NETIF_DEFAULT_ETH();
  g_netif = esp_netif_new(&nc);
  glue = esp_eth_new_netif_glue(ethernet);
  return g_netif && glue && esp_netif_attach(g_netif, glue) == ESP_OK && esp_eth_start(ethernet) == ESP_OK;
}
}  // namespace

void stop() {
  apiRelease();
  if (g_started && !g_failed && ethernet) esp_eth_stop(ethernet);
  if (glue) esp_eth_del_netif_glue(glue);
  if (g_netif) esp_netif_destroy(g_netif);
  if (ethernet) esp_eth_driver_uninstall(ethernet);
  if (phy) phy->del(phy);
  if (mac) mac->del(mac);
  glue = nullptr;
  g_netif = nullptr;
  ethernet = nullptr;
  phy = nullptr;
  mac = nullptr;
  g_started = g_join = g_failed = g_connected = false;
}

void connect(const char *ssid, const char *, bool) {
  stop();
  if (strcmp(ssid, kStudioNetwork) != 0 || !openEthernet()) {
    stop();
    g_failed = true;
  }
  g_started = g_join = true;
}

State poll() { return state(); }
#else

// Events are delivered on a different task. They report the outcome; only the
// network worker starts or retries connections, so it cannot race a reconnect
// launched by a disconnect event while the driver is shutting down.
std::atomic<State> g_state{State::Off};
std::atomic<bool> g_station_started{false};
std::atomic<uint8_t> g_reason{0};  // why the station last lost or failed its network
// Owned by the network worker (connect() and poll()).
bool g_joining = false;
int g_attempts = 0;
int64_t g_join_started = 0;
constexpr int kJoinAttempts = 4;  // a weak signal often fails the first handshake
struct ScanHint { std::string ssid; uint8_t channel; };
std::vector<ScanHint> g_scan_hints;
int64_t g_scan_done = 0;
constexpr int64_t kScanHintUs = 90 * 1000000LL;  // leave time to type a password
bool g_fast_join = false;

uint8_t takeScanChannel(const char *ssid, bool allowed) {
  uint8_t channel = 0;
  if (allowed && g_started && esp_timer_get_time() - g_scan_done <= kScanHintUs) {
    for (const auto &hint : g_scan_hints)
      if (hint.ssid == ssid) { channel = hint.channel; break; }
  }
  std::vector<ScanHint>{}.swap(g_scan_hints);  // one use; no remembered AP affinity
  return channel;
}

void clearStaConfig(wifi_config_t &c) {
  volatile uint8_t *p = c.sta.password;
  for (size_t i = 0; i < sizeof c.sta.password; ++i) p[i] = 0;
}

void onEvent(void *, esp_event_base_t base, int32_t id, void *data) {
  if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
    g_station_started = true;
  } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_STOP) {
    g_station_started = false;
  } else if (g_station_started && base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
    if (data) g_reason = static_cast<const wifi_event_sta_disconnected_t *>(data)->reason;
    auto expected = State::Connecting;
    if (!g_state.compare_exchange_strong(expected, State::Failed) && expected == State::Connected)
      g_state.compare_exchange_strong(expected, State::Failed);
  } else if (g_station_started && base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
    auto expected = State::Connecting;
    g_state.compare_exchange_strong(expected, State::Connected);
  }
}

bool start() {
  if (g_started) return true;
  static bool once = false;
  if (!once) {
    if (esp_netif_init() != ESP_OK) return false;
    const esp_err_t e = esp_event_loop_create_default();
    if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) return false;
    esp_event_handler_instance_t wifi_events;
    if (esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, onEvent, nullptr, &wifi_events) != ESP_OK)
      return false;
    if (esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, onEvent, nullptr, nullptr) != ESP_OK) {
      esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_events);
      return false;
    }
    once = true;
  }
  wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
  const esp_err_t init = esp_wifi_init(&cfg);
  if (init != ESP_OK) {
    const auto m = hal::memInfo();
    hal::log("[net] Wi-Fi init failed: %s, free=%u largest=%u\n", esp_err_to_name(init),
             unsigned(m.data_free), unsigned(m.data_largest));
    return false;
  }
  g_netif = esp_netif_create_default_wifi_sta();
  esp_err_t e = g_netif ? esp_wifi_set_storage(WIFI_STORAGE_RAM) : ESP_ERR_NO_MEM;
  if (e == ESP_OK) e = esp_wifi_set_mode(WIFI_MODE_STA);
  if (e == ESP_OK) e = esp_wifi_start();
  if (e != ESP_OK) {
    hal::log("[net] Wi-Fi start failed: %s\n", esp_err_to_name(e));
    if (g_netif) esp_netif_destroy_default_wifi(g_netif);
    g_netif = nullptr;
    esp_wifi_deinit();
    return false;
  }
  g_started = true;
  return true;
}
}  // namespace

void connect(const char *ssid, const char *pass, bool use_recent_scan) {
  const uint8_t channel = takeScanChannel(ssid, use_recent_scan);
  if (!start()) {
    g_state = State::Failed;
    return;
  }
  wifi_config_t c = {};
  snprintf(reinterpret_cast<char *>(c.sta.ssid), sizeof c.sta.ssid, "%s", ssid);
  snprintf(reinterpret_cast<char *>(c.sta.password), sizeof c.sta.password, "%s", pass ? pass : "");
  // ESP-IDF searches this channel first, then the others if no AP matches.
  // Don't pin the BSSID: an AP can move or disappear when joining a mesh.
  c.sta.channel = channel;
  c.sta.scan_method = channel ? WIFI_FAST_SCAN : WIFI_ALL_CHANNEL_SCAN;
  c.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
  g_fast_join = channel != 0;
  g_state = State::Connecting;
  g_reason = 0;
  g_joining = true;
  g_attempts = 1;
  g_join_started = esp_timer_get_time();
  esp_err_t configured = esp_wifi_set_config(WIFI_IF_STA, &c);
  if (configured != ESP_OK && g_fast_join) {
    c.sta.channel = 0;
    c.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    g_fast_join = false;
    configured = esp_wifi_set_config(WIFI_IF_STA, &c);
  }
  clearStaConfig(c);
  if (configured != ESP_OK || esp_wifi_connect() != ESP_OK) g_state = State::Failed;
}

// A failed handshake is tried again on the running driver instead of a full radio
// restart and the worker's retry pause.
State poll() {
  const State st = g_state;
  if (!g_joining) return st;
  const unsigned ms = unsigned((esp_timer_get_time() - g_join_started) / 1000);
  if (st == State::Connected) {
    g_joining = false;
    hal::log("[net] joined in %u ms, attempt %d\n", ms, g_attempts);
  } else if (st == State::Failed) {
    const unsigned reason = g_reason;
    const bool wrong_password = reason == WIFI_REASON_AUTH_FAIL;
    if (g_attempts < kJoinAttempts && !wrong_password) {
      hal::log("[net] join attempt %d failed after %u ms, reason %u; trying again\n", g_attempts, ms, reason);
      ++g_attempts;
      if (g_fast_join) {
        // Retry with the ordinary strongest-AP search, not just the first match.
        wifi_config_t c = {};
        esp_err_t configured = esp_wifi_get_config(WIFI_IF_STA, &c);
        if (configured == ESP_OK) {
          c.sta.channel = 0;
          c.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
          configured = esp_wifi_set_config(WIFI_IF_STA, &c);
        }
        clearStaConfig(c);
        g_fast_join = false;
        if (configured != ESP_OK) {
          g_joining = false;
          hal::log("[net] could not restore full Wi-Fi search: %s\n", esp_err_to_name(configured));
          return State::Failed;
        }
      }
      auto failed = State::Failed;
      if (g_state.compare_exchange_strong(failed, State::Connecting)) {
        g_reason = 0;
        if (esp_wifi_connect() != ESP_OK) g_state = State::Failed;
      }
      return g_state;
    }
    g_joining = false;
    hal::log("[net] join failed after %u ms and %d attempts, reason %u\n", ms, g_attempts, reason);
  }
  return st;
}

void stop() {
  apiRelease();
  g_state = State::Off;
  g_station_started = false;
  g_joining = g_fast_join = false;
  std::vector<ScanHint>{}.swap(g_scan_hints);
  if (g_started) {  // off for real: a game gets the radio's memory back
    esp_wifi_stop();
    esp_netif_destroy_default_wifi(g_netif);
    esp_wifi_deinit();
    g_netif = nullptr;
  }
  g_started = false;
}
#endif

#ifdef ARCLET_STUDIO_QEMU
// A virtual console has no radio. Studio carries its ESP-NOW packets between the running
// consoles over UDP: a packet sent to the host reaches every other console that said hello.
namespace {
constexpr uint16_t kAirPort = 47147;  // arclet_studio/air.py
constexpr uint32_t kHelloMs = 1000;
int air = -1;
uint32_t helloAt = 0;

bool toAir(const void *p, int n) {
  esp_netif_ip_info_t addr{};
  if (air < 0 || state() != State::Connected || esp_netif_get_ip_info(g_netif, &addr) != ESP_OK) return false;
  sockaddr_in host{};
  host.sin_family = AF_INET;
  host.sin_port = htons(kAirPort);
  host.sin_addr.s_addr = addr.gw.addr;
  return sendto(air, p, n, MSG_DONTWAIT, reinterpret_cast<sockaddr *>(&host), sizeof host) == n;
}
}  // namespace

bool localBegin() {
  connect(kStudioNetwork, "");
  if (g_failed) return false;
  air = socket(AF_INET, SOCK_DGRAM, 0);
  helloAt = 0;
  if (air >= 0) return true;
  stop();
  return false;
}

void localEnd() {
  if (air >= 0) close(air);
  air = -1;
  stop();
}

// Like the radio, it does not say whether anybody heard the packet.
bool localSend(const void *p, int n) {
  if (n < 20 || n > 250) return false;
  toAir(p, n);
  return true;
}

int localReceive(void *p, int capacity) {
  const uint32_t now = hal::millis() | 1;
  const uint8_t hello = 0;
  if ((!helloAt || now - helloAt >= kHelloMs) && toAir(&hello, 1)) helloAt = now;
  if (air < 0) return 0;
  uint8_t data[250];
  const int n = recv(air, data, sizeof data, MSG_DONTWAIT);
  if (n < 20 || n > capacity) return 0;
  memcpy(p, data, n);
  return n;
}
#else
namespace {
struct Datagram { uint8_t size, data[250]; };
struct Inbox { Datagram entries[8]; unsigned head = 0, count = 0; };
Inbox *inbox = nullptr;
portMUX_TYPE inboxLock = portMUX_INITIALIZER_UNLOCKED;
constexpr uint8_t broadcast[6] = {255,255,255,255,255,255};

// Called by the Wi-Fi task. No allocation, game calls or waiting for queue space.
void receiveNow(const esp_now_recv_info_t *, const uint8_t *data, int n) {
  if (n < 20 || n > 250) return;
  portENTER_CRITICAL(&inboxLock);
  if (inbox && inbox->count < 8) {
    auto &d = inbox->entries[(inbox->head + inbox->count++) % 8];
    d.size = n;
    memcpy(d.data, data, n);
  }
  portEXIT_CRITICAL(&inboxLock);
}
}

bool localBegin() {
  if (!start()) return false;
  constexpr uint8_t channel = 6;
  if (esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE) != ESP_OK ||
      esp_now_init() != ESP_OK) {
    stop();
    return false;
  }
  esp_now_peer_info_t peer{};
  memcpy(peer.peer_addr, broadcast, sizeof broadcast);
  peer.channel = channel;
  peer.ifidx = WIFI_IF_STA;
  inbox = new (std::nothrow) Inbox;
  if (!inbox || esp_now_add_peer(&peer) != ESP_OK || esp_now_register_recv_cb(receiveNow) != ESP_OK) {
    localEnd();
    return false;
  }
  return true;
}

void localEnd() {
  esp_now_unregister_recv_cb();
  esp_now_deinit();
  portENTER_CRITICAL(&inboxLock);
  Inbox *old = inbox;
  inbox = nullptr;
  portEXIT_CRITICAL(&inboxLock);
  delete old;
  stop();
}

bool localSend(const void *p, int n) {
  return esp_now_send(broadcast, static_cast<const uint8_t *>(p), n) == ESP_OK;
}

int localReceive(void *p, int capacity) {
  int n = 0;
  portENTER_CRITICAL(&inboxLock);
  if (inbox && inbox->count) {
    auto &d = inbox->entries[inbox->head++ % 8];
    --inbox->count;
    if (d.size <= capacity) {
      n = d.size;
      memcpy(p, d.data, n);
    }
  }
  portEXIT_CRITICAL(&inboxLock);
  return n;
}
#endif

State state() {
#ifdef ARCLET_STUDIO_QEMU
  if (!g_started || !g_join) return State::Off;
  esp_netif_ip_info_t addr{};
  g_connected = g_netif && esp_netif_is_netif_up(g_netif) &&
                esp_netif_get_ip_info(g_netif, &addr) == ESP_OK && addr.ip.addr != 0;
  if (g_connected) return State::Connected;
  return g_failed ? State::Failed : State::Connecting;
#else
  return g_state;
#endif
}

std::string ip() {
  esp_netif_ip_info_t i;
  if (state() != State::Connected || !g_netif || esp_netif_get_ip_info(g_netif, &i) != ESP_OK) return "";
  char b[16];
  snprintf(b, sizeof b, IPSTR, IP2STR(&i.ip));
  return b;
}

int rssi() {
#ifdef ARCLET_STUDIO_QEMU
  return 0;  // virtual Ethernet has no radio signal strength
#else
  wifi_ap_record_t ap;
  return state() == State::Connected && esp_wifi_sta_get_ap_info(&ap) == ESP_OK ? ap.rssi : 0;
#endif
}

std::vector<Seen> scan() {
#ifdef ARCLET_STUDIO_QEMU
  return {{kStudioNetwork, 0, true}};
#else
  std::vector<Seen> out;
  g_scan_hints.clear();
  const int64_t scan_started = esp_timer_get_time();
  if (!start()) return out;
  // The driver refuses to scan while it joins a network (the saved one may be out of
  // range for 20 s): stop joining. The network worker joins again after the scan.
  auto joining = State::Connecting;
  if (g_state.compare_exchange_strong(joining, State::Off)) esp_wifi_disconnect();
  esp_err_t started = esp_wifi_scan_start(nullptr, true);
  if (started == ESP_ERR_WIFI_STATE) {
    hal::delayMs(300);
    started = esp_wifi_scan_start(nullptr, true);
  }
  if (started != ESP_OK) {
    hal::log("[net] Wi-Fi scan failed: %s\n", esp_err_to_name(started));
    return out;
  }
  uint16_t n = 0;
  esp_wifi_scan_get_ap_num(&n);
  int8_t power = 0;
  esp_wifi_get_max_tx_power(&power);
  hal::log("[net] scan: %u access points in %u ms, tx power %d (0.25 dBm)\n", unsigned(n),
           unsigned((esp_timer_get_time() - scan_started) / 1000), int(power));
  n = std::min<uint16_t>(n, 32);
  std::vector<wifi_ap_record_t> recs(n);
  if (n && esp_wifi_scan_get_ap_records(&n, recs.data()) != ESP_OK) n = 0;
  esp_wifi_clear_ap_list();
  for (uint16_t i = 0; i < n; i++) {
    const std::string s(reinterpret_cast<const char *>(recs[i].ssid));
    if (s.empty()) continue;  // hidden network
    bool dup = false;
    for (auto &x : out) dup |= x.ssid == s;
    if (!dup) {
      out.push_back({s, int(recs[i].rssi), recs[i].authmode == WIFI_AUTH_OPEN});
      if (recs[i].primary) g_scan_hints.push_back({s, recs[i].primary});
    }
  }
  g_scan_done = esp_timer_get_time();
  std::sort(out.begin(), out.end(), [](const Seen &a, const Seen &b) { return a.rssi > b.rssi; });
  return out;
#endif
}

void timeSync() {
  if (esp_sntp_enabled()) esp_sntp_stop();
  esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
  esp_sntp_setservername(0, "time.google.com");
  esp_sntp_setservername(1, "pool.ntp.org");
  esp_sntp_init();
#if defined(ARCLET_STUDIO_S3)
  netdiag::event("time", "sntp_start", 0, esp_sntp_enabled() ? 0 : -1);
#endif
}
bool timeValid() { return unixTime() > kMinValidUnixTime; }
int64_t unixTime() { return int64_t(time(nullptr)); }
int64_t unixTimeMillis() {
  timeval now{};
  if (gettimeofday(&now, nullptr) != 0 || now.tv_sec <= kMinValidUnixTime) return 0;
  return int64_t(now.tv_sec) * 1000 + now.tv_usec / 1000;
}

namespace {
esp_err_t openRequest(const char *service, esp_http_client_handle_t c, int length) {
  const uint32_t began = netdiag::start();
  netdiag::event(service, "open_start", 0);
  esp_err_t result;
  {
    hal::Handshake quick;
    result = esp_http_client_open(c, length);
  }
  netdiag::end(service, "open_end", began, result);
#if defined(ARCLET_STUDIO_S3)
  if (result != ESP_OK) {
    int mbed = 0;
    const esp_err_t tls = esp_http_client_get_and_clear_last_tls_error(c, &mbed, nullptr);
    if (tls == ESP_ERR_ESP_TLS_CANNOT_RESOLVE_HOSTNAME) {
      netdiag::end(service, "dns_failed", began, tls);
    } else if (tls != ESP_OK || mbed) {
      netdiag::end(service, "tls_error", began, tls == ESP_OK ? mbed : tls);
    }
  }
#endif
  return result;
}

int64_t readHeaders(const char *service, esp_http_client_handle_t c) {
  [[maybe_unused]] const uint32_t began = netdiag::start();
  netdiag::event(service, "headers_start", 0);
  const int64_t len = esp_http_client_fetch_headers(c);
#if defined(ARCLET_STUDIO_S3)
  netdiag::end(service, "headers_end", began, len < 0 ? int(len) : esp_http_client_get_status_code(c));
#endif
  return len;
}
}  // namespace

// ---- Arclet Network: one client for every request to it. The client keeps the TLS
// session, so a new connection resumes it (no key exchange, no certificate chain), and keeps
// its connection while requests follow each other. No redirect, retry of an answered
// request, body logging or game access.
namespace {
esp_http_client_handle_t g_api = nullptr;
api::HeaderSink g_header_sink = nullptr;  // the current request's response headers
void *g_header_ctx = nullptr;
std::string g_api_origin;
bool g_api_open = false;    // a connection may still be open
uint32_t g_api_used = 0;    // when the last request ended
// An older socket may have been closed by the server: reconnect (resumed) instead.
constexpr uint32_t kApiIdleMs = 45000;

uint32_t nowMs() { return uint32_t(esp_timer_get_time() / 1000); }

std::string originOf(const char *url) {
  const char *host = strstr(url, "://");
  const char *path = host ? strchr(host + 3, '/') : nullptr;
  return path ? std::string(url, size_t(path - url)) : std::string(url);
}

esp_err_t onApiEvent(esp_http_client_event_t *event) {
  if (event->event_id == HTTP_EVENT_ON_HEADER && g_header_sink && event->header_key && event->header_value)
    g_header_sink(g_header_ctx, event->header_key, event->header_value);
  return ESP_OK;
}
}  // namespace

namespace api {
// The client set up for this request. reused = it goes over a connection already open.
esp_http_client_handle_t begin(const char *url, esp_http_client_method_t method, int timeout_ms, bool &reused,
                               const char *content_type, uint32_t max_idle_ms) {
  const std::string origin = originOf(url);
  if (g_api && origin != g_api_origin) {
    esp_http_client_cleanup(g_api);
    g_api = nullptr;
    g_api_open = false;
  }
  if (!g_api) {
    esp_http_client_config_t cfg = {};
    cfg.url = url;
    cfg.crt_bundle_attach = esp_crt_bundle_attach;
    cfg.timeout_ms = timeout_ms;
    cfg.disable_auto_redirect = true;
    cfg.method = method;
    cfg.user_agent = "Arclet";
    cfg.keep_alive_enable = true;
    cfg.save_client_session = true;
    cfg.event_handler = onApiEvent;
    g_api = esp_http_client_init(&cfg);
    if (!g_api) return nullptr;
    g_api_origin = origin;
  } else {
    if (g_api_open && nowMs() - g_api_used >= std::min(kApiIdleMs, max_idle_ms)) {
      esp_http_client_close(g_api);
      g_api_open = false;
    }
    if (esp_http_client_set_url(g_api, url) != ESP_OK) return nullptr;
    esp_http_client_set_method(g_api, method);
    esp_http_client_set_timeout_ms(g_api, timeout_ms);
  }
  if (content_type) esp_http_client_set_header(g_api, "Content-Type", content_type);
  else esp_http_client_delete_header(g_api, "Content-Type");
  reused = g_api_open;
  return g_api;
}

// Opens the request; a new connection says how long it took (resumed ones are quick).
bool open(esp_http_client_handle_t c, size_t length, bool reused) {
  const uint32_t started = nowMs();
  const esp_err_t opened = openRequest("api", c, int(length));
  const bool ok = opened == ESP_OK;
  if (!ok) {
    int mbed = 0;
    const esp_err_t tls = esp_http_client_get_and_clear_last_tls_error(c, &mbed, nullptr);
    apiFailure = mbed ? -(0x10000 + abs(mbed)) : tls != ESP_OK ? -tls : -opened;
  }
  if (!reused)
    hal::log("[net] Arclet Network %s in %u ms, code %x\n", ok ? "connected" : "not reached",
             unsigned(nowMs() - started), ok ? 0u : unsigned(-apiFailure));
  return ok;
}

void watchHeaders(HeaderSink sink, void *ctx) {
  g_header_sink = sink;
  g_header_ctx = ctx;
}

void done(esp_http_client_handle_t c, bool keep, bool answered) {
  keep = keep && esp_http_client_is_complete_data_received(c) && esp_http_client_is_persistent_connection(c);
  if (answered && !keep) {
    // Body bytes that came with the headers wait in the client's cache until read, and a
    // closed connection does not clear it: the next reply would begin with them. Read
    // what is left of this reply first (an error's body, say), for half a second at most.
    esp_http_client_set_timeout_ms(c, 250);
    const uint32_t started = nowMs();
    char scrap[64];
    while (nowMs() - started < 500 && esp_http_client_read(c, scrap, sizeof scrap) > 0) {}
  }
  if (!keep) esp_http_client_close(c);
  g_api_open = keep;
  g_api_used = nowMs();
  g_header_sink = nullptr;
  g_header_ctx = nullptr;
}
}  // namespace api

void apiRelease() {
  if (g_api && g_api_open) esp_http_client_close(g_api);
  g_api_open = false;
}

static int post(const char *url, const std::string &body, std::string *response, Receive receive, void *ctx,
                size_t responseLimit = 0) {
  // A new connection also has to reach the server and finish a TLS handshake. On a weak
  // signal that takes far longer than a request on an open one.
  const int kConnectMs = receive ? 20000 : 12000;
  constexpr int kReplyMs = 6000;
  constexpr uint32_t kAgainMs = 8000;  // the player waits: no second try after a long one
  const uint32_t started = nowMs();
  for (int attempt = 0;; ++attempt) {
    bool reused = false;
    auto c = api::begin(url, HTTP_METHOD_POST, kConnectMs, reused, "application/json");
    if (!c) {
      apiFailure = kApiNoMemory;
      return 0;
    }
    if (reused && !receive) esp_http_client_set_timeout_ms(c, kReplyMs);
    int status = 0;
    bool answered = false;
    apiFailure = kApiNone;
    const bool opened = api::open(c, body.size(), reused);
    if (opened) apiFailure = kApiNoReply;
    if (opened && esp_http_client_write(c, body.data(), body.size()) == int(body.size()) &&
        readHeaders("api", c) >= 0) {
      answered = true;
      apiFailure = kApiBadReply;  // counts only while there is no status
      status = esp_http_client_get_status_code(c);
      const uint32_t body_started = netdiag::start();
      netdiag::event("api", "body_start", 0);
      if (status == 200 && receive) {
        const auto length = esp_http_client_get_content_length(c);
        if (length <= 0 || length > 4 * 1024 * 1024 + 4096) status = 0;
        else {
          struct Stream { esp_http_client_handle_t client; size_t left; } stream{c, size_t(length)};
          status = receive(ctx, uint32_t(length), [](void *opaque, uint8_t *dst, size_t count) {
            auto &s = *static_cast<Stream *>(opaque);
            if (count > s.left) return false;
            while (count) {
              int n = esp_http_client_read(s.client, reinterpret_cast<char *>(dst), int(count));
              if (n <= 0) return false;
              dst += n;
              count -= n;
              s.left -= n;
            }
            // Release TLS buffers before the installer allocates the inflate workspace.
            if (!s.left) esp_http_client_close(s.client);
            return true;
          }, &stream);
        }
      } else if (status == 200) {
        const size_t limit = responseLimit ? responseLimit : (strstr(url, "/social") || strstr(url, "/lobby")) ? 2048 : 768;
        response->resize(limit);
        int n = esp_http_client_read_response(c, response->data(), response->size());
        if (n <= 0 || !esp_http_client_is_complete_data_received(c)) status = 0;
        else response->resize(n);
      } else if (status == 409 && response) {  // says what is in the way
        response->resize(256);
        const int n = esp_http_client_read_response(c, response->data(), response->size());
        response->resize(n > 0 ? n : 0);
      }
      netdiag::end("api", "body_end", body_started, status);
    }
    api::done(c, answered && status == 200 && !receive, answered);
    // The server has not seen the request if the connection did not open, or if it closed a
    // connection kept from before while that was idle: then once more, on a fresh one.
    if (answered || (opened && !reused) || attempt || nowMs() - started > kAgainMs ||
        state() != State::Connected) return status;
  }
}

// The certificate names the server, so its clock can be believed; SNTP has no such check.
// Certificate dates are not checked (CONFIG_MBEDTLS_HAVE_TIME_DATE), so no time is needed first.
bool timeFromServer(const char *url) {
  int64_t now = 0;
  bool reused = false, answered = false;
  auto c = api::begin(url, HTTP_METHOD_GET, 8000, reused, nullptr);
  if (!c) return false;
  api::watchHeaders([](void *ctx, const char *name, const char *value) {
    if (!strcasecmp(name, "Date")) *static_cast<int64_t *>(ctx) = httpDate(value);
  }, &now);
  if (api::open(c, 0, reused)) answered = readHeaders("time", c) >= 0;
  api::done(c, answered, answered);
  if (!answered || now <= kMinValidUnixTime) return false;
  if (!timeValid()) {
    const timeval tv{time_t(now), 0};
    settimeofday(&tv, nullptr);
  }
  return true;
}

int postJson(const char *url, const std::string &body, std::string &response, size_t responseLimit) {
  return post(url, body, &response, nullptr, nullptr, responseLimit);
}

int postStream(const char *url, const std::string &body, Receive receive, void *ctx) {
  return post(url, body, nullptr, receive, ctx);
}

namespace {
esp_http_client_handle_t getClient(const char *url, bool probe) {
  esp_http_client_config_t cfg = {};
  cfg.url = url;
  cfg.disable_auto_redirect = true;  // get() enforces each caller's redirect policy
  cfg.crt_bundle_attach = esp_crt_bundle_attach;
  cfg.timeout_ms = probe ? 3000 : 20000;
  cfg.buffer_size = 2048;
  cfg.buffer_size_tx = 2048;  // GitHub download redirects carry long urls
  cfg.user_agent = "Arclet";
  esp_http_client_handle_t c = esp_http_client_init(&cfg);
  if (!c) {
    const auto ram = hal::memInfo();
    hal::log("[net] HTTP init failed: free=%u largest=%u\n", unsigned(ram.data_free), unsigned(ram.data_largest));
  }
  return c;
}

int get(esp_http_client_handle_t c, Sink sink, void *ctx, int32_t *content_length, bool probe,
        bool *reusable = nullptr, bool allowRedirect = true) {
  int status = -2;
  bool retried = false;
  for (int hop = 0; hop < 6;) {
    const esp_err_t opened = openRequest("http", c, 0);
    const int64_t len = opened == ESP_OK ? readHeaders("http", c) : -1;
    if (len < 0) {
      status = opened == ESP_OK ? -7 : -3;
      hal::log("[net] HTTP %s failed at hop %d: %ld\n", opened == ESP_OK ? "headers" : "open", hop,
               long(opened == ESP_OK ? len : opened));
      // The request is a GET and nothing has reached the sink yet.
      if (probe || retried || state() != State::Connected) break;
      retried = true;
      esp_http_client_close(c);
      esp_http_client_clear_response_buffer(c);
      continue;
    }
    status = esp_http_client_get_status_code(c);
    if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
      netdiag::event("http", "redirect", 0, status);
      if (probe || !allowRedirect) break;
      // Discard the redirect response with its socket; a peer may close it even
      // when the next URL has the same host. No redirect body is needed.
      esp_http_client_close(c);
      esp_http_client_clear_response_buffer(c);
      const esp_err_t redirected = esp_http_client_set_redirection(c);
      if (redirected != ESP_OK) {
        hal::log("[net] HTTP redirect failed at hop %d: %s\n", hop, esp_err_to_name(redirected));
        status = -8;
        break;
      }
      status = -2;
      hop++;
      continue;
    }
    if (probe) {
      const auto m = hal::memInfo();
      hal::log("[network] TLS free=%u largest=%u\n", unsigned(m.data_free), unsigned(m.data_largest));
    }
    if (content_length) *content_length = int32_t(len);
    if (status != 200) break;
    const uint32_t body_started = netdiag::start();
    netdiag::event("http", "body_start", 0);
    constexpr size_t kChunk = 2048;
    std::unique_ptr<uint8_t[]> buf(new (std::nothrow) uint8_t[kChunk]);
    if (!buf) {
      hal::log("[net] not enough RAM for HTTP body buffer\n");
      status = -1;
      netdiag::end("http", "body_end", body_started, status);
      break;
    }
    for (;;) {
      const int n = esp_http_client_read(c, reinterpret_cast<char *>(buf.get()), kChunk);
      if (n < 0) {
        status = -4;
        break;
      }
      if (n == 0) {
        if (!esp_http_client_is_complete_data_received(c)) status = -5;
        break;
      }
      if (!sink(ctx, buf.get(), size_t(n))) {
        status = -6;
        break;
      }
    }
    netdiag::end("http", "body_end", body_started, status);
    if (reusable)
      *reusable = status == 200 && hop == 0 && esp_http_client_is_persistent_connection(c);
    break;
  }
  return status;
}
}  // namespace

int httpGet(const char *url, Sink sink, void *ctx, int32_t *content_length, bool probe) {
  auto c = getClient(url, probe);
  if (!c) return -1;
  const int status = get(c, sink, ctx, content_length, probe);
  esp_http_client_cleanup(c);
  return status;
}

GetPairStatus httpGetPair(const GetRequest &first, const GetRequest &second) {
  auto c = getClient(first.url, false);
  if (!c) return {-1, 0};
  bool reusable = false;
  GetPairStatus status{get(c, first.sink, first.ctx, nullptr, false, &reusable, false), 0};
  if (reusable) {
    // The first body is complete and the connection is still on the original origin.
    esp_http_client_clear_response_buffer(c);
    status.second = esp_http_client_set_url(c, second.url) == ESP_OK
                        ? get(c, second.sink, second.ctx, nullptr, false, nullptr, false)
                        : -1;
  }
  esp_http_client_cleanup(c);
  if (status.first == 200 && !reusable) {
    auto signatureClient = getClient(second.url, false);
    status.second = signatureClient ? get(signatureClient, second.sink, second.ctx, nullptr, false, nullptr, false) : -1;
    if (signatureClient) esp_http_client_cleanup(signatureClient);
  }
  return status;
}

}  // namespace arclet::hal::net
