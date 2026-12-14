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
  // Before the first installation key, every profile is local-only.
  for (int i = 0; i < Profiles::limit; ++i)
    hal::kv::setStr(Profiles::key("aid_link", i).c_str(), "0");
  hal::kv::setStr("aid_device", key.c_str());
  return hal::kv::getStr("aid_device", "");
}

void quoted(std::string &body, const std::string &value) {
  body += '"';
  for (unsigned char c : value) {
    if (c < 32) {
      constexpr char hex[] = "0123456789abcdef";
      body += "\\u00";
      body += hex[c >> 4];
      body += hex[c & 15];
      continue;
    }
    if (c == '"' || c == '\\') body += '\\';
    body += c;
  }
  body += '"';
}

void field(std::string &body, const char *name, const std::string &value) {
  if (value.empty()) return;
  body += ",\"";
  body += name;
  body += "\":";
  quoted(body, value);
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
  field(body, "action", q.action);
  field(body, "code", q.code);
  field(body, "operation", q.operation);
  if (q.op == Op::Lobby && !q.game.empty()) {
    if (q.sessionLimit) {
      body += ",\"limit\":" + std::to_string(q.sessionLimit);
      body += (q.sessionFlags&1) ? ",\"public\":true" : ",\"public\":false";
      body += (q.sessionFlags&2) ? ",\"late\":true" : ",\"late\":false";
      field(body,"detail",q.detail);
    }
    field(body, "game", q.game);
    body += ",\"version\":" + std::to_string(q.version);
  }
  if (q.op==Op::Social && q.version) body += ",\"version\":"+std::to_string(q.version);
  if (q.op==Op::Package && q.operation=="test") field(body,"game",q.game);
  field(body, "text", q.text);
  if (q.cursor) body += ",\"cursor\":" + std::to_string(q.cursor);
  field(body, "password", q.password);
  field(body, "email", q.email);
  field(body, "recovery", q.recovery);
  field(body, "ticket", q.ticket);
  if (q.job) body += ",\"job\":" + std::to_string(q.job);
  if (q.op == Op::Sync) {
    if (q.action == "home") {
      body += ",\"pull\":true";
      const auto &a = q.award;
      if (a.valid()) {
        body += ",\"award\":{\"goal\":" + std::to_string(a.goal) + ",\"progress\":" + std::to_string(a.progress);
        field(body, "game", a.game);
        field(body, "code", a.code);
        field(body, "title", a.title);
        body += "}";
      }
    }
    body += ",\"games\":{" + q.games + "},\"free\":" + std::to_string(q.available);
    if (!q.titles.empty()) {
      body += ",\"titles\":{";
      for (const auto &[id, title] : q.titles) {
        if (body.back() != '{') body += ',';
        quoted(body, id);
        body += ':';
        quoted(body, title);
      }
      body += '}';
    }
    field(body, "firmware", q.firmware);
    field(body, "outcome", q.outcome);
    field(body, "detail", q.detail);
  }
  if (q.op >= Op::Me)
    field(body, "token", hal::kv::getStr(key.c_str(), ""));
  body += "}";
  constexpr const char *paths[] = {"register", "login", "recover", "start", "poll", "finish", "me", "logout", "sync?java=1&tests=1", "pending", "accept", "reject", "package", "social", "links", "detach", "lobby", "console-name"};
  std::string response;
  auto url = std::string(ARCLET_NETWORK_URL "/api/v1/id/") + paths[int(q.op)];
  if (q.op == Op::Package) {
    out.game = q.game;
    out.operation=q.operation;
    downloadJava(url, body, out);
    return out;
  }
  constexpr size_t cloudPartReply = 2*identity::kCloudChunkBytes + 512;  // hex payload plus JSON envelope
  out.status = hal::net::postJson(url.c_str(), body, response, q.action == "cloudPart" ? cloudPartReply : 0);
  if (out.status == 401 && (q.op == Op::Me || q.op == Op::Logout || q.op == Op::Sync))
    hal::kv::setStr(key.c_str(), "");
  if (out.status != 200) return out;
  json::Value result;
  if (!json::parse(response, result)) return {};
  out.nick = result["nick"].asString();
  out.owner = result["owner"].b;
  out.canCreate = result["canCreate"].b;
  out.capacity = int(result["capacity"].asNumber());
  out.unread = int(result["unread"].asNumber());
  if (q.op == Op::Sync || q.op == Op::ConsoleName) {
    out.value = result["value"].asString();
    if (!out.value.empty() && out.value.size() <= 48 && out.value != hal::kv::getStr("console_name", ""))
      hal::kv::setStr("console_name", out.value.c_str());
    if (q.op == Op::ConsoleName) return out;
  }
  if (q.op == Op::Social || q.op == Op::Links || q.op == Op::Lobby) {
    if (q.op == Op::Lobby) {
      const auto &room = result["lobby"];
      out.code = room["code"].asString();
      if (out.code.empty()) out.code=result["code"].asString();
      out.value=result["value"].asString();
      out.game = room["game"].asString();
      out.version = uint32_t(room["version"].asNumber());
      out.host = room["host"].b;
      out.started = room["started"].b;
      out.ticket = result["ticket"].asString();
      out.matchHost = result["matchHost"].asString();
      if ((q.action == "ticket" || q.action == "worldJoin") && out.ticket.size() != 64) return {};
    }
    out.next = uint64_t(result["next"].asNumber());
    for (auto &row : result["items"].items) {
      auto &i = out.items.emplace_back();
      i.id = uint64_t(row["id"].asNumber());
      i.unread = int(row["unread"].asNumber());
      i.online = int(row["online"].asNumber());
      i.nick = row["nick"].asString();
      i.state = row["state"].asString();
      i.status = row["status"].asString();
      i.avatar = row["avatar"].asString();
      i.game = row["game"].asString();
      i.text = row["text"].asString();
      i.at = row["at"].asString();
    }
    return out;
  }
  if (q.op >= Op::Sync) {
    if (q.op == Op::Sync) {
      out.next = uint64_t(result["next"].asNumber());
      const auto &a = result["award"];
      out.award = {a["game"].asString(), a["code"].asString(), a["title"].asString(),
                   uint32_t(a["goal"].asNumber()), uint32_t(a["progress"].asNumber())};
    }
    const auto &command = result["command"];
    out.job = uint64_t(command["id"].asNumber());
    out.game = command["game"].asString();
    out.code = command["hash"].asString();
    out.operation = command["operation"].asString();
    out.requester = command["nick"].asString();
    return out;
  }
  out.code = result["code"].asString();
  out.ticket = result["ticket"].asString();
  out.recovery = result["recovery"].asString();
  if (q.op == Op::Start && (out.ticket.size() != 64 || out.code.size() != 8)) return {};
  if (q.op == Op::Start || q.op == Op::Poll || q.op == Op::Me) return out;
  auto token = result["token"].asString();
  if (q.op != Op::Logout && (token.size() != 64 || out.nick.empty())) return {};
  if (!token.empty()) hal::kv::setStr(Profiles::key("aid_link", slot).c_str(), "1");
  hal::kv::setStr(key.c_str(), token.c_str());
  // Still return the one-time recovery key if NVS is full.
  if (hal::kv::getStr(key.c_str(), "") != token) out.status = 507;
  return out;
}
}  // namespace arclet::network
