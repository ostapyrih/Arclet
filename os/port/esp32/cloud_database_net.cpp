#include "hal/hal.h"
#include "hal/net.h"
#include "kernel/cloud_database_wire.h"
#include "port/esp32/api_client.h"
#include "kernel/arclet_network.h"

#include <algorithm>
#include <climits>
#include <cstdio>
#include <cstring>
#include <string>
#include <psa/crypto.h>

namespace arclet::hal::net {
namespace {
using namespace cloud_database;
constexpr auto kOrigin = "https://arclet.ostapyrih.com";
constexpr std::string_view kLaunch = "/api/v1/id/cloud-data-launch";
constexpr std::string_view kData = "/api/v1/cloud-data/database/";
constexpr std::string_view kFiles = "/api/v1/cloud-data/files/";
struct Headers {
  Response &reply;
  bool valid = true, seenSchema = false, seenRevision = false, seenMime = false;
  bool json = false, binary = false, seenEncoding = false, seenSum = false;
  char sum[65]{};
};

bool hashFile(std::string_view data, char (&text)[65]) {
  uint8_t digest[32];
  // This buffer was bounded by the fixed native profile before hashing.
  const auto *bytes = reinterpret_cast<const unsigned char *>(data.data());
  size_t written = 0;
  if (psa_crypto_init() != PSA_SUCCESS ||
      psa_hash_compute(PSA_ALG_SHA_256, bytes, data.size(), digest, sizeof digest, &written) != PSA_SUCCESS ||
      written != sizeof digest) return false;
  constexpr char digits[] = "0123456789abcdef";
  for (size_t i = 0; i < sizeof digest; ++i) {
    text[2*i] = digits[digest[i] >> 4]; text[2*i+1] = digits[digest[i] & 15];
  }
  text[64] = 0;
  return true;
}

void onHeader(void *opaque, const char *name, const char *value) {
  auto &h = *static_cast<Headers *>(opaque);
  uint64_t n;
  if (!strcasecmp(name, "Arclet-Schema")) {
    if (h.seenSchema || !unsignedValue({value, strnlen(value, 11)}, n, UINT32_MAX) || !n) h.valid = false;
    else h.reply.schema = uint32_t(n);
    h.seenSchema = true;
  } else if (!strcasecmp(name, "Arclet-Revision")) {
    if (h.seenRevision || !unsignedValue({value, strnlen(value, 21)}, n, INT64_MAX) || !n) h.valid = false;
    else h.reply.revision = n;
    h.seenRevision = true;
  } else if (!strcasecmp(name, "Arclet-Sha256")) {
    if (h.seenSum || !hex({value,strnlen(value,65)},64)) h.valid = false;
    else memcpy(h.sum, value, 64);
    h.seenSum = true;
  } else if (!strcasecmp(name, "Content-Type")) {
    if (h.seenMime) h.valid = false;
    h.seenMime = true;
    h.json = !strcmp(value, "application/json");
    h.binary = !strcmp(value, "application/octet-stream");
  } else if (!strcasecmp(name, "Content-Encoding")) {
    if (h.seenEncoding || strcmp(value, "identity")) h.valid = false;
    h.seenEncoding = true;
  }
}

bool pathOK(const Request &r) {
  if (r.method == Method::GameService) return r.path == "/api/v1/id/game-services" && r.bearer.empty() && !r.files;
  if (r.method == Method::Launch) return r.path == kLaunch && hex(r.bearer, 64);
  const auto base = r.files ? kFiles : kData;
  if (r.path.substr(0, base.size()) != base || !credential(r.bearer)) return false;
  const auto tail = r.path.substr(base.size());
  const auto split = tail.find('/');
  return split != std::string_view::npos && label(tail.substr(0,split)) && label(tail.substr(split+1));
}

// One request on the shared Arclet Network client. Its own headers leave with it, and the
// connection stays open only after a complete answer (keep).
struct Call {
  esp_http_client_handle_t c;
  bool keep = false, answered = false;
  ~Call() {
    if (!c) return;
    for (auto name : {"Authorization", "Arclet-Schema", "Arclet-Revision", "Arclet-Sha256"}) esp_http_client_delete_header(c, name);
    api::done(c, keep, answered);
  }
};
struct Auth {
  char bearer[76]{};
  explicit Auth(std::string_view token) {
    memcpy(bearer,"Bearer ",7);
    if (!token.empty()) memcpy(bearer+7,token.data(),token.size());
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
  const bool scoped = r.method == Method::GameService;
  const bool launch = r.method == Method::Launch || scoped;
  const bool put = r.method == Method::Put;
  const bool read = r.method == Method::Get || launch;
  if ((launch || put) != !r.body.empty() || (read && !cap) ||
      (!read && (!r.schema || r.revision > INT64_MAX))) return {ARC_DATABASE_INVALID};

  char uploadSum[65]{};
  if (r.files && put && !hashFile(r.body, uploadSum)) return {ARC_DATABASE_PROTOCOL};
  Auth auth(r.bearer);
  std::string url(scoped ? ARCLET_NETWORK_URL : kOrigin);
  url += r.path;
  const auto method = launch ? HTTP_METHOD_POST : put ? HTTP_METHOD_PUT : read ? HTTP_METHOD_GET : HTTP_METHOD_DELETE;
  for (int attempt = 0;; ++attempt) {
    Response response;
    Headers headers{response};
    bool reused = false, answered = false;
    // A PUT is never sent twice, so it never goes over a kept connection that the server
    // may have closed meanwhile: it opens one (resuming the session, a fraction of a second).
    Call call{api::begin(url.c_str(), method, 2750, reused, launch ? "application/json" : put ? r.files ? "application/octet-stream" : "application/json" : nullptr,
                         put ? 0 : UINT32_MAX)};
    const auto c = call.c;
    if (!c) return {ARC_DATABASE_NO_MEMORY};
    api::watchHeaders(onHeader, &headers);
    const auto header = [&](const char *name, const char *value) {
      return esp_http_client_set_header(c,name,value) == ESP_OK;
    };
    if (!scoped && !header("Authorization", auth.bearer)) return {ARC_DATABASE_PROTOCOL};
    if (r.files && put && !header("Arclet-Sha256", uploadSum)) return {ARC_DATABASE_PROTOCOL};
    if (!read) {
      char schema[16], revision[24];
      snprintf(schema,sizeof schema,"%lu", (unsigned long)r.schema);
      snprintf(revision,sizeof revision,"%llu", (unsigned long long)r.revision);
      if (!header("Arclet-Schema",schema) || !header("Arclet-Revision",revision))
        return {ARC_DATABASE_PROTOCOL};
    }
    const char *why = "";
    const auto started = hal::millis();
    const auto result = [&]() -> Response {
      if (!stillActive(ctx)) return {ARC_DATABASE_CANCELLED};
      if (!api::open(c, r.body.size(), reused)) return {ARC_DATABASE_OFFLINE};
      for (size_t at = 0; at < r.body.size();) {
        if (!stillActive(ctx)) return {ARC_DATABASE_CANCELLED};
        const int count = int(std::min<size_t>(512,r.body.size()-at));
        const auto got = esp_http_client_write(c,r.body.data()+at,count);
        if (got <= 0 || got > count) return {ARC_DATABASE_OFFLINE};
        at += size_t(got);
      }
      const int64_t len = esp_http_client_fetch_headers(c);
      if (len < 0) return {ARC_DATABASE_OFFLINE};
      answered = call.answered = true;
      response.status = esp_http_client_get_status_code(c);
      if (response.status < 200 || response.status > 599) { why = "status"; return {ARC_DATABASE_PROTOCOL}; }
      if (response.status != 200 && response.status != 204) return {response.status};
      if (!headers.valid ||
          (!launch && r.method != Method::Delete && (!headers.seenSchema || !headers.seenRevision))) {
        why = headers.valid ? "no schema or revision" : "bad header";
        return {ARC_DATABASE_PROTOCOL};
      }
      if (!read) {
        // A 204 has no length: esp_http_client calls every such reply chunked, so
        // completeness is the check here, not the chunked flag.
        if (response.status != 204 || len != 0 || !esp_http_client_is_complete_data_received(c)) {
          why = "write reply";
          return {ARC_DATABASE_PROTOCOL};
        }
        call.keep = true;
        return response;
      }
      const bool typeOK = r.files ? headers.binary && headers.seenSum : headers.json;
      if (r.files && response.status == 200 && typeOK && len > int64_t(cap)) return {413};
      if (response.status != 200 || esp_http_client_is_chunked_response(c) || !typeOK || len <= 0 ||
          len > int64_t(cap)) {
        why = esp_http_client_is_chunked_response(c) ? "chunked" : !typeOK ? "type" : "length";
        return {ARC_DATABASE_PROTOCOL};
      }
      for (size_t at = 0; at < size_t(len);) {
        if (!stillActive(ctx)) return {ARC_DATABASE_CANCELLED};
        const auto n = esp_http_client_read(c,out+at,int(std::min<size_t>(512,size_t(len)-at)));
        if (n <= 0) return {ARC_DATABASE_OFFLINE};
        at += size_t(n);
      }
      if (!esp_http_client_is_complete_data_received(c)) { why = "incomplete"; return {ARC_DATABASE_PROTOCOL}; }
      if (r.files) {
        char digest[65];
        if (!hashFile({out,size_t(len)},digest) || strcmp(digest,headers.sum)) { why = "checksum"; return {ARC_DATABASE_PROTOCOL}; }
      }
      response.length = uint16_t(len);
      call.keep = true;
      return response;
    }();
    // What each exchange did, so a failure on a console says where. No credentials or data.
    static constexpr const char *kNames[] = {"GET", "PUT", "DELETE", "launch", "game-service"};
    hal::log("[database] %s %ld len=%u %s%s %lu ms%s%s\n", kNames[int(r.method)], long(result.status),
             unsigned(result.length), reused ? "kept" : "new", attempt ? " retry" : "",
             (unsigned long)(hal::millis() - started), *why ? " protocol: " : "", why);
    // Only a kept connection can fail before the server saw anything (closed while idle);
    // then once more on a fresh one, while there is time. A PUT never gets here reused.
    if (scoped || answered || !reused || attempt || result.status != ARC_DATABASE_OFFLINE || !stillActive(ctx)) return result;
  }
}
}
