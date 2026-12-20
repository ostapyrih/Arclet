#include "cloud_database_wire.h"
#include "kernel/json.h"
#include <algorithm>
#include <cstring>
#include <new>
#include <string>

namespace arclet::cloud_database {
void Lease::clear() {
  volatile char *p = token;
  for (size_t i = 0; i < sizeof token; ++i) p[i] = 0;
  expiresUs = 0;
  launch = 0;
  files = false;
}
namespace {
void erase(std::string &secret) {
  volatile char *p = secret.data();
  for (size_t i = 0; i < secret.size(); ++i) p[i] = 0;
}

bool gameId(const char (&id)[28]) {
  const auto *const end = static_cast<const char *>(memchr(id, 0, sizeof id));
  if (!end || end == id) return false;
  for (auto *c = id; c != end; ++c)
    if (!((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '_' || *c == '-')) return false;
  return true;
}

std::string ticketBody(const Scope &scope, std::string_view device, bool files) {
  std::string body("{\"game\":\"");
  body.reserve(320);
  body += scope.game;
  body += "\",\"version\":" + std::to_string(scope.version) + ",\"sha512\":\"";
  constexpr char digits[] = "0123456789abcdef";
  for (auto byte : scope.digest) {
    body += digits[byte >> 4];
    body += digits[byte & 15];
  }
  body += "\",\"device\":\"";
  body += device;
  body += "\",\"slot\":" + std::to_string(scope.slot) + ",\"job\":" + std::to_string(scope.job);
  if (scope.developer) body += ",\"developer\":true";
  if (files) body += ",\"kind\":\"files\"";
  body += "}";
  return body;
}

bool takeLease(std::string &reply, Lease &lease, uint32_t launch, uint64_t started) {
  json::Value value;
  if (!json::parse(reply, value)) { erase(reply); return false; }
  erase(reply);
  const auto found = value.fields.find("credential");
  if (found == value.fields.end()) return false;
  auto &token = found->second.str;
  const double ttl = value["expiresIn"].asNumber(-1);
  const bool valid = value.fields.size() == 2 && found->second.kind == json::Value::String &&
                     ttl >= 1 && ttl <= 120 && int(ttl) == ttl && credential(token);
  if (valid) {
    memcpy(lease.token, token.data(), 68);
    lease.expiresUs = started + uint64_t(ttl) * 1000000;
    lease.launch = launch;
  }
  erase(token);
  return valid;
}
}

Response transact(Work &work, std::string_view installation, std::string_view deviceSession,
                  Lease &lease, const Transport &wire) {
  if (!wire.current(wire.ctx)) return {ARC_DATABASE_CANCELLED};
  if (!work.scope.active() || work.scope.slot >= 4 || work.scope.version > 0xffffff || work.scope.job > INT64_MAX ||
      !gameId(work.scope.game) || !hex(installation,64) || !hex(deviceSession,64) ||
      !std::any_of(std::begin(work.scope.digest), std::end(work.scope.digest), [](uint8_t b) { return b != 0; }))
    return {ARC_DATABASE_UNAVAILABLE};
  const auto started = wire.now(wire.ctx);
  if (lease.files != work.files || lease.launch != work.launch || lease.expiresUs <= started + 3000000 || !credential(lease.token)) {
    lease.clear();
    auto body = ticketBody(work.scope, installation, work.files);
    std::string reply(160, '\0');
    // The device credential only goes to the same-origin dedicated launch route.
    Response result = wire.send(wire.ctx, {Method::Launch, "/api/v1/id/cloud-data-launch",
                                      deviceSession, body}, reply.data(), reply.size());
    erase(body);
    if (!wire.current(wire.ctx)) { erase(reply); return {ARC_DATABASE_CANCELLED}; }
    if (result.status != 200) {
      erase(reply);
      // A successful HTTP status without a credential must never pass preflight.
      return {result.status >= 200 && result.status < 300 ? ARC_DATABASE_PROTOCOL : result.status};
    }
    if (result.length == 0 || result.length > reply.size()) { erase(reply); return {ARC_DATABASE_PROTOCOL}; }
    reply.resize(result.length);
    if (!takeLease(reply, lease, work.launch, started)) return {ARC_DATABASE_PROTOCOL};
    lease.files = work.files;
  }
  if (!wire.current(wire.ctx)) return {ARC_DATABASE_CANCELLED};
  if (wire.now(wire.ctx) >= lease.expiresUs) { lease.clear(); return {401}; }
  if (work.request.method == 0)
    return {work.scope.studio && work.scope.developer && !work.scope.job &&
            work.files == work.scope.allowFiles && work.files != work.scope.allowDatabase ? 204 : ARC_DATABASE_INVALID};
  const auto &r = work.request;
  std::string path(work.files ? "/api/v1/cloud-data/files/" : "/api/v1/cloud-data/database/");
  path += r.collection;
  path += '/';
  path += r.key;
  Response result;
  auto *stream = work.files && r.reserved ? &work : nullptr;
  if (r.method == ARC_DATABASE_GET) {
    work.payload.reset(new(std::nothrow) char[ARC_DATABASE_MAX_JSON]);
    if (!work.payload) return {ARC_DATABASE_NO_MEMORY};
    result = wire.send(wire.ctx, {Method::Get, path, lease.token, {}, 0, 0, work.files, stream}, work.payload.get(), ARC_DATABASE_MAX_JSON);
  } else {
    const bool put = r.method == ARC_DATABASE_PUT;
    if (put && !work.payload && !work.stage) return {ARC_DATABASE_INVALID};
    const auto body = put && !work.stage ? std::string_view(work.payload.get(), r.length) : std::string_view{};
    result = wire.send(wire.ctx, {put ? Method::Put : Method::Delete, path, lease.token, body,
                         r.revision,r.schema,work.files,stream}, nullptr, 0);
  }
  if (!wire.current(wire.ctx)) return {ARC_DATABASE_CANCELLED};
  // No automatic retry of any operation. Retrying a timed-out PUT can race another device.
  if (result.status == 401 || result.status == 403) lease.clear();
  if ((result.status == 200 || result.status == 204) &&
      ((r.method == ARC_DATABASE_GET) != (result.status == 200))) return {ARC_DATABASE_PROTOCOL};
  if (result.status == 200) {
    if (result.length < (work.files ? 1 : 2) || result.length > (stream && work.stage ? kFileLimit : uint32_t(ARC_DATABASE_MAX_JSON))) return {ARC_DATABASE_PROTOCOL};
    if (work.files) return result;
    auto data = std::string_view(work.payload.get(), result.length);
    const auto first = data.find_first_not_of(" \t\r\n"), last = data.find_last_not_of(" \t\r\n");
    if (first == std::string_view::npos || data[first] != '{' || data[last] != '}') return {ARC_DATABASE_PROTOCOL};
  }
  return result;
}
}
