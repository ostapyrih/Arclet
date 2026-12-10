// Wi-Fi, scan, SNTP and HTTP(S) on ESP32 (Arduino WiFi + ESP-IDF http client).
#include <WiFi.h>
#include <esp_crt_bundle.h>
#include <esp_http_client.h>
#include <time.h>

#include <algorithm>

#include "hal/hal.h"
#include "hal/net.h"

namespace arclet::hal::net {

namespace {
bool g_started = false;
}  // namespace

void connect(const char *ssid, const char *pass) {
  WiFi.persistent(false);  // the kernel keeps the network; nothing in the Wi-Fi driver's own storage
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(ssid, pass);
  g_started = true;
}

void stop() {
  if (g_started) {
    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
  }
  g_started = false;
}

State state() {
  if (!g_started) return State::Off;
  switch (WiFi.status()) {
    case WL_CONNECTED: return State::Connected;
    case WL_CONNECT_FAILED:
    case WL_NO_SSID_AVAIL: return State::Failed;
    default: return State::Connecting;
  }
}

std::string ip() { return WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString().c_str() : ""; }
int rssi() { return WiFi.status() == WL_CONNECTED ? WiFi.RSSI() : 0; }

std::vector<Seen> scan() {
  if (!g_started) {
    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    g_started = true;
  }
  std::vector<Seen> out;
  const int n = WiFi.scanNetworks();
  for (int i = 0; i < n; i++) {
    const std::string s = WiFi.SSID(i).c_str();
    if (s.empty()) continue;  // hidden network
    bool dup = false;
    for (auto &x : out) dup |= x.ssid == s;
    if (!dup) out.push_back({s, int(WiFi.RSSI(i)), WiFi.encryptionType(i) == WIFI_AUTH_OPEN});
  }
  WiFi.scanDelete();
  std::sort(out.begin(), out.end(), [](const Seen &a, const Seen &b) { return a.rssi > b.rssi; });
  return out;
}

void timeSync() { configTime(0, 0, "pool.ntp.org", "time.google.com"); }
bool timeValid() { return time(nullptr) > 1700000000; }
int64_t unixTime() { return int64_t(time(nullptr)); }

int httpGet(const char *url, Sink sink, void *ctx, int32_t *content_length) {
  esp_http_client_config_t cfg = {};
  cfg.url = url;
  cfg.crt_bundle_attach = esp_crt_bundle_attach;
  cfg.timeout_ms = 20000;
  cfg.buffer_size = 2048;
  cfg.buffer_size_tx = 2048;  // GitHub download redirects carry long urls
  cfg.user_agent = "Arclet";
  esp_http_client_handle_t c = esp_http_client_init(&cfg);
  if (!c) return -1;
  int status = -2;
  for (int hop = 0; hop < 6; hop++) {
    if (esp_http_client_open(c, 0) != ESP_OK) {
      status = -3;
      break;
    }
    const int64_t len = esp_http_client_fetch_headers(c);
    status = esp_http_client_get_status_code(c);
    if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
      esp_http_client_flush_response(c, nullptr);
      esp_http_client_set_redirection(c);
      continue;
    }
    if (content_length) *content_length = int32_t(len);
    if (status != 200) break;
    static uint8_t buf[2048];
    for (;;) {
      const int n = esp_http_client_read(c, reinterpret_cast<char *>(buf), sizeof buf);
      if (n < 0) {
        status = -4;
        break;
      }
      if (n == 0) {
        if (!esp_http_client_is_complete_data_received(c)) status = -5;
        break;
      }
      if (!sink(ctx, buf, size_t(n))) {
        status = -6;
        break;
      }
    }
    break;
  }
  esp_http_client_close(c);
  esp_http_client_cleanup(c);
  return status;
}

}  // namespace arclet::hal::net
