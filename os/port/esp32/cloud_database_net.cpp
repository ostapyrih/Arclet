#include "hal/net.h"
#include "kernel/cloud_database_wire.h"

#include <esp_crt_bundle.h>
#include <esp_http_client.h>
#include <algorithm>
#include <climits>
#include <cstdio>
#include <cstring>
#include <string>

namespace arclet::hal::net {
namespace {
using namespace cloud_database;
constexpr auto kOrigin = "https://arclet.ostapyrih.com";
constexpr std::string_view kLaunch = "/api/v1/id/cloud-data-launch";
constexpr std::string_view kData = "/api/v1/cloud-data/database/";
struct Headers {
  Response &reply;
  bool valid = true, seenSchema = false, seenRevision = false, seenMime = false;
  bool json = false, seenEncoding = false;
};

esp_err_t onHeader(esp_http_client_event_t *event) {
  if (event->event_id != HTTP_EVENT_ON_HEADER) return ESP_OK;
  auto &h = *static_cast<Headers *>(event->user_data);
  const auto *name = event->header_key, *value = event->header_value;
  if (!name || !value) return ESP_OK;
  uint64_t n;
  if (!strcasecmp(name, "Arclet-Schema")) {
    if (h.seenSchema || !unsignedValue({value, strnlen(value, 11)}, n, UINT32_MAX) || !n) h.valid = false;
    else h.reply.schema = uint32_t(n);
    h.seenSchema = true;
  } else if (!strcasecmp(name, "Arclet-Revision")) {
    if (h.seenRevision || !unsignedValue({value, strnlen(value, 21)}, n, INT64_MAX) || !n) h.valid = false;
    else h.reply.revision = n;
    h.seenRevision = true;
  } else if (!strcasecmp(name, "Content-Type")) {
    if (h.seenMime) h.valid = false;
    h.seenMime = true;
    h.json = !strcmp(value, "application/json");
  } else if (!strcasecmp(name, "Content-Encoding")) {
    if (h.seenEncoding || strcmp(value, "identity")) h.valid = false;
    h.seenEncoding = true;
  }
  return ESP_OK;
}

bool pathOK(const Request &r) {
  if (r.method == Method::Launch) return r.path == kLaunch && hex(r.bearer, 64);
  if (r.path.substr(0, kData.size()) != kData || !credential(r.bearer)) return false;
  const auto tail = r.path.substr(kData.size());
  const auto split = tail.find('/');
  return split != std::string_view::npos && label(tail.substr(0,split)) && label(tail.substr(split+1));
}

struct Client {
  esp_http_client_handle_t c;
  ~Client() {
    if (c) { esp_http_client_close(c); esp_http_client_cleanup(c); }
  }
};
struct Auth {
  char bearer[76]{};
  explicit Auth(std::string_view token) {
    memcpy(bearer,"Bearer ",7);
    memcpy(bearer+7,token.data(),token.size());
  }
  ~Auth() {
    volatile char *p = bearer;
    for (size_t i = 0; i < sizeof bearer; ++i) p[i] = 0;
  }
};
}

cloud_database::Response cloudDatabaseHttp(const cloud_database::Request &r, char *out, size_t cap,
                                           bool (*stillActive)(void *), void *ctx) {
  using namespace cloud_database;
  if (!stillActive(ctx)) return {ARC_DATABASE_CANCELLED};
  if (state() != State::Connected || !timeValid()) return {ARC_DATABASE_OFFLINE};
  if (!pathOK(r) || cap > ARC_DATABASE_MAX_JSON || (cap && !out) || r.body.size() > ARC_DATABASE_MAX_JSON)
    return {ARC_DATABASE_INVALID};
  const bool launch = r.method == Method::Launch;
  const bool put = r.method == Method::Put;
  const bool read = r.method == Method::Get || launch;
  if ((launch || put) != !r.body.empty() || (read && !cap) ||
      (!read && (!r.schema || r.revision > INT64_MAX))) return {ARC_DATABASE_INVALID};

  Response response;
  Headers headers{response};
  Auth auth(r.bearer);
  std::string url(kOrigin);
  url += r.path;
  esp_http_client_config_t config{};
  config.url = url.c_str();
  config.transport_type = HTTP_TRANSPORT_OVER_SSL;
  config.crt_bundle_attach = esp_crt_bundle_attach;
  config.disable_auto_redirect = true;
  config.timeout_ms = 2750;
  config.buffer_size = 512;
  config.buffer_size_tx = 512;
  config.method = launch ? HTTP_METHOD_POST : put ? HTTP_METHOD_PUT : read ? HTTP_METHOD_GET : HTTP_METHOD_DELETE;
  config.event_handler = onHeader;
  config.user_data = &headers;
  Client client{esp_http_client_init(&config)};
  const auto c = client.c;
  if (!c) return {ARC_DATABASE_NO_MEMORY};
  const auto header = [&](const char *name, const char *value) {
    return esp_http_client_set_header(c,name,value) == ESP_OK;
  };
  if (!header("Authorization", auth.bearer) || ((launch || put) && !header("Content-Type","application/json")))
    return {ARC_DATABASE_PROTOCOL};
  if (!read) {
    char schema[16], revision[24];
    snprintf(schema,sizeof schema,"%lu", (unsigned long)r.schema);
    snprintf(revision,sizeof revision,"%llu", (unsigned long long)r.revision);
    if (!header("Arclet-Schema",schema) || !header("Arclet-Revision",revision))
      return {ARC_DATABASE_PROTOCOL};
  }
  if (!stillActive(ctx)) return {ARC_DATABASE_CANCELLED};
  if (esp_http_client_open(c,int(r.body.size())) != ESP_OK) return {ARC_DATABASE_OFFLINE};
  for (size_t at = 0; at < r.body.size();) {
    if (!stillActive(ctx)) return {ARC_DATABASE_CANCELLED};
    const int count = int(std::min<size_t>(512,r.body.size()-at));
    const auto got = esp_http_client_write(c,r.body.data()+at,count);
    if (got <= 0 || got > count) return {ARC_DATABASE_OFFLINE};
    at += size_t(got);
  }
  const int64_t len = esp_http_client_fetch_headers(c);
  if (len < 0) return {ARC_DATABASE_OFFLINE};
  response.status = esp_http_client_get_status_code(c);
  if (response.status < 200 || response.status > 599) return {ARC_DATABASE_PROTOCOL};
  if (response.status != 200 && response.status != 204) return {response.status};
  if (!headers.valid || esp_http_client_is_chunked_response(c) ||
      (!launch && r.method != Method::Delete && (!headers.seenSchema || !headers.seenRevision))) return {ARC_DATABASE_PROTOCOL};
  if (!read) return response.status == 204 && len == 0 ? response : Response{ARC_DATABASE_PROTOCOL};
  if (response.status != 200 || !headers.json || len <= 0 || len > int64_t(cap))
    return {ARC_DATABASE_PROTOCOL};
  for (size_t at = 0; at < size_t(len);) {
    if (!stillActive(ctx)) return {ARC_DATABASE_CANCELLED};
    const auto n = esp_http_client_read(c,out+at,int(std::min<size_t>(512,size_t(len)-at)));
    if (n <= 0) return {ARC_DATABASE_OFFLINE};
    at += size_t(n);
  }
  if (!esp_http_client_is_complete_data_received(c)) return {ARC_DATABASE_PROTOCOL};
  response.length = uint16_t(len);
  return response;
}
}
