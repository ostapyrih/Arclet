#include "identity.h"
#include "kernel/arclet_network.h"
#include "kernel/json.h"
#include "kernel/network.h"
#include "hal/hal.h"
#include "hal/storage.h"
#include "profiles.h"

namespace arclet::network {
namespace {
std::string installation() {
  auto key = hal::kv::getStr("aid_device", "");
  if (!key.empty()) return key;
  // Only called with the radio running, when esp_random has hardware entropy.
  for (int i = 0; i < 8; ++i) {
    char part[9];
    snprintf(part, sizeof part, "%08x", unsigned(hal::random32()));
    key += part;
  }
  hal::kv::setStr("aid_device", key.c_str());
  return hal::kv::getStr("aid_device", "");
}

void field(std::string &body, const char *name, const std::string &value) {
  if (value.empty()) return;
  body += ",\"";
  body += name;
  body += "\":\"";
  for (char c : value) {
    if (c == '"' || c == '\\') body += '\\';
    body += c;
  }
  body += '"';
}
}  // namespace

identity::Reply runIdentity(int slot, const identity::Request &q) {
  using identity::Op;
  identity::Reply out;
  if (slot < 0 || slot >= Profiles::limit || hal::net::state() != hal::net::State::Connected ||
      !hal::net::timeValid()) return out;
  const auto device = installation();
  if (device.size() != 64) return out;
  const auto key = Profiles::key("aid_token", slot);
  std::string body = "{\"slot\":" + std::to_string(slot);
  field(body, "device", device);
  field(body, "nick", q.nick);
  field(body, "password", q.password);
  field(body, "email", q.email);
  field(body, "recovery", q.recovery);
  field(body, "ticket", q.ticket);
  if (q.op == Op::Me || q.op == Op::Logout)
    field(body, "token", hal::kv::getStr(key.c_str(), ""));
  body += "}";
  constexpr const char *paths[] = {"register", "login", "recover", "start", "poll", "finish", "me", "logout"};
  std::string response;
  auto url = std::string(ARCLET_NETWORK_URL "/api/v1/id/") + paths[int(q.op)];
  out.status = hal::net::postJson(url.c_str(), body, response);
  if (out.status == 401 && (q.op == Op::Me || q.op == Op::Logout))
    hal::kv::setStr(key.c_str(), "");
  if (out.status != 200) return out;
  json::Value result;
  if (!json::parse(response, result)) return {};
  out.nick = result["nick"].asString();
  out.owner = result["owner"].b;
  out.code = result["code"].asString();
  out.ticket = result["ticket"].asString();
  out.recovery = result["recovery"].asString();
  if (q.op == Op::Start && (out.ticket.size() != 64 || out.code.size() != 8)) return {};
  if (q.op == Op::Start || q.op == Op::Poll || q.op == Op::Me) return out;
  auto token = result["token"].asString();
  if (q.op != Op::Logout && (token.size() != 64 || out.nick.empty())) return {};
  hal::kv::setStr(key.c_str(), token.c_str());
  // Still return the one-time recovery key if NVS is full.
  if (hal::kv::getStr(key.c_str(), "") != token) out.status = 507;
  return out;
}
}  // namespace arclet::network
