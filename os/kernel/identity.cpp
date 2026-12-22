#include "kernel/devmode.h"
#include "kernel/game_policy.h"
#include "identity.h"
#include "game_icon.h"
#include "kernel/arclet_network.h"
#include "kernel/json.h"
#include "kernel/network.h"
#include "hal/hal.h"
#include "hal/storage.h"
#include "profiles.h"

#if defined(ESP_PLATFORM) && !defined(ARCLET_STUDIO_QEMU) && !defined(ARCLET_SIM)
#if !defined(ARCLET_TEST_EFUSE)
#include "sdkconfig.h"
#endif
#if CONFIG_IDF_TARGET_ESP32 || CONFIG_IDF_TARGET_ESP32S3
#include "esp_mac.h"
#define ARCLET_FACTORY_SERIAL_INPUT 1
#endif
#endif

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
struct ConfirmedOwner {
  int slot=-1;
  std::string token,nick;
  void forget() {
    for(volatile char *p=token.data(), *end=p+token.size();p!=end;++p) *p=0;
    token.clear();nick.clear();slot=-1;
  }
};
ConfirmedOwner syncOwner; // RAM-only; never log or persist the session credential.

void encodeGamePreference(std::string &body,const volumes::GamePreference &p){
  body += ",\"gameStorage\":{\"policy\":\"" + std::string(volumes::policyName(p.policy)) +
          "\",\"baseRevision\":" + std::to_string(p.revision) + ",\"dirty\":" + (p.dirty?"true":"false");
  if(p.ack) body += ",\"ackRevision\":" + std::to_string(p.ack);
  body += '}';
}
bool readGamePreference(const json::Value &value, volumes::RemotePreference &out){
  auto revision=[](const json::Value &v, uint64_t &n) {
    const auto d=v.asNumber();
    if(v.kind!=json::Value::Number||!(d>0&&d<=double(volumes::game_pref::maxRevision))||double(uint64_t(d))!=d) return false;
    n=uint64_t(d);return true;
  };
  if(value.kind!=json::Value::Object || !volumes::parsePolicy(value["policy"].asString(),out.policy) ||
     !revision(value["revision"],out.revision)) return false;
  if(value.fields.count("pending")){
    const auto &v=value["pending"];
    if(v.kind!=json::Value::Object || !volumes::parsePolicy(v["policy"].asString(),out.pendingPolicy) ||
       !revision(v["revision"],out.pending) || out.pending<=out.revision)return false;
  }
  if(value.fields.count("conflict") && value["conflict"].kind!=json::Value::Bool)return false;
  out.conflict=value["conflict"].b;return true;
}
#ifdef ARCLET_FACTORY_SERIAL_INPUT
// Only the identity worker accesses this per-profile state. It lives in RAM
// and is scoped to the exact token the server used to ask the owner for input.
std::string wantsFactorySerial[Profiles::limit];

std::string factoryMAC() {
  uint8_t mac[6] = {};
  if (esp_efuse_mac_get_default(mac) != ESP_OK || (mac[0] & 1)) return {};
  if ((mac[0] | mac[1] | mac[2] | mac[3] | mac[4] | mac[5]) == 0) return {};
  constexpr char hex[] = "0123456789abcdef";
  std::string result;
  result.reserve(12);
  for (auto byte : mac) {
    result += hex[byte >> 4];
    result += hex[byte & 15];
  }
  return result;
}
#endif
}  // namespace

#ifdef ARCLET_STUDIO_QEMU
std::string consoleKey() { return installation(); }
#endif

identity::Reply runIdentity(int slot, const identity::Request &q) {
  using identity::Op;
  identity::Reply out;
  if (slot < 0 || slot >= Profiles::limit || hal::net::state() != hal::net::State::Connected) return out;
  if (!hal::net::timeValid()) {
    out.failure = hal::net::kApiNoTime;
    return out;
  }
  const auto device = installation();
  if (device.size() != 64) {
    out.failure = hal::net::kApiNoDevice;
    return out;
  }
  const auto key = Profiles::key("aid_token", slot);
  const auto clock = Profiles::key("aid_clock", slot);
  const auto credential = q.op >= Op::Me ? hal::kv::getStr(key.c_str(), "") : std::string{};
  const bool preferenceSync = q.op==Op::Sync && q.action=="home" && !credential.empty();
  volumes::GamePreference sentPreference;
  const bool sendPreference = preferenceSync && syncOwner.slot==slot && syncOwner.token==credential &&
                              volumes::gamePolicyForOwner(syncOwner.nick,sentPreference);
#ifdef ARCLET_FACTORY_SERIAL_INPUT
  const bool homeSync = q.op == Op::Sync && q.action == "home";
  const bool sendFactorySerial = homeSync && !credential.empty() && credential == wantsFactorySerial[slot];
  if (homeSync) wantsFactorySerial[slot].clear();
#endif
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
    }
    // Runtime sends the instance key even when no session limit is supplied.
    field(body, "detail", q.detail);
    field(body, "game", q.game);
    body += ",\"version\":" + std::to_string(q.version);
  }
  if (q.op==Op::Social && q.version) body += ",\"version\":"+std::to_string(q.version);
  if ((q.op==Op::Package && q.operation=="test") || q.op==Op::AwardArt) field(body,"game",q.game);
  field(body, "text", q.text);
  if (q.cursor) body += ",\"cursor\":" + std::to_string(q.cursor);
  field(body, "password", q.password);
  field(body, "email", q.email);
  field(body, "recovery", q.recovery);
  field(body, "ticket", q.ticket);
  if (q.job) body += ",\"job\":" + std::to_string(q.job);
  if (q.op == Op::Sync) {
    if(sendPreference) encodeGamePreference(body,sentPreference);
    // Development services answer only to a console that says this in its owner's session.
    if (devmode::on()) body += ",\"devMode\":true";
    if (q.action == "home") {
      body += ",\"pull\":true";
      if (q.play) {
        body += ",\"play\":{\"minutes\":" + std::to_string(q.play->minutes) +
                ",\"version\":" + std::to_string(q.play->version);
        field(body,"game",q.play->game);
        field(body,"scope",q.play->scope);
        field(body,"session",q.play->session);
        body += "}";
      }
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
    if (q.hasStorage) {
      auto volume = [&body](const identity::StorageVolume &v) {
        using State = identity::StorageVolume::State;
        if (v.state == State::Mounted) {
          body += "{\"state\":\"mounted\",\"total\":" + std::to_string(v.total) + ",\"free\":" + std::to_string(v.free) + "}";
        } else {
          const char *state = v.state == State::NeedsFormat ? "needs_format" : v.state == State::Unavailable ? "unavailable" : "unknown";
          body += "{\"state\":\"";
          body += state;
          body += "\"}";
        }
      };
      body += ",\"storage\":{\"internal\":";
      volume(q.internalStorage);
      body += ",\"sd\":";
      volume(q.sdStorage);
      body += "}";
    }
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
#ifdef ARCLET_FACTORY_SERIAL_INPUT
    if (sendFactorySerial) field(body, "factoryMac", factoryMAC());
#endif
    field(body, "firmware", q.firmware);
    if (!q.board.empty()) field(body, "board", q.board);
    if (!q.target.empty()) field(body, "target", q.target);
    field(body, "outcome", q.outcome);
    field(body, "detail", q.detail);
  }
  if (q.op >= Op::Me)
    field(body, "token", credential);
  body += "}";
  constexpr const char *paths[] = {"register", "login", "recover", "start", "poll", "finish", "me", "logout", "sync?java=1", "pending", "accept", "reject", "package", "social", "links", "detach", "lobby", "console-name", "award-art", "reset"};
  std::string response;
  auto url = std::string(ARCLET_NETWORK_URL "/api/v1/id/") + paths[int(q.op)];
  // Do not claim tests at all without a pinned public key. Ordinary Java,
  // Store, account and cloud traffic does not require the test authority.
#ifdef ARCLET_TEST_SIGNER_HEX
  if (q.op == Op::Sync && q.action == "home") url += "&tests=1&testlease=1";
  if (q.op == Op::Package && q.operation == "test") url += "?testlease=1";
#else
  if (q.op == Op::Package && q.operation == "test") return out;
#endif
  if (q.op == Op::Sync) url += "&javaicon=1&placement=1&gameprefs=1";
  if (q.op == Op::Pending || q.op == Op::Package) url += url.find('?') == std::string::npos ? "?placement=1" : "&placement=1";
  if (q.op == Op::Package) {
    out.game = q.game;
    out.destination = q.destination;
    out.packageBytes = q.packageBytes;
    out.operation = q.operation;
    out.importRuntime = q.importRuntime;
    downloadPackage(url, body, out, q.importIcon);
    return out;
  }
  constexpr size_t cloudPartReply = 2*identity::kCloudChunkBytes + 512;  // hex payload plus JSON envelope
  // Normal 768-byte cap plus one bounded icon and its JSON envelope.
  constexpr size_t javaSyncReply = 1536; // includes bounded storage policy/pending revision
  size_t replyLimit = q.op == Op::Sync ? javaSyncReply : 0;
  if (q.action == "cloudPart") replyLimit = cloudPartReply;
  if (q.op == Op::AwardArt) replyLimit = 1400; // 512 packed bytes in hex + envelope
#ifdef ARCLET_TEST_SIGNER_HEX
  const bool pullsTests = q.op == Op::Sync && q.action == "home";
  if (pullsTests) replyLimit = 1792; // normal 768-byte cap + signed permit, time and envelope
  const uint64_t requestedUs = pullsTests ? hal::micros64() : 0;
#endif
  out.status = hal::net::postJson(url.c_str(), body, response, replyLimit);
  if (!out.status) out.failure = hal::net::apiFailure;
  if (out.status == 401 && (q.op == Op::Me || q.op == Op::Logout || q.op == Op::Sync) &&
      credential == hal::kv::getStr(key.c_str(), "")) {
    hal::kv::setStr(clock.c_str(), "");
    hal::kv::setStr(key.c_str(), "");
  }
  if(syncOwner.slot==slot && syncOwner.token==credential &&
     (out.status==401 || (out.status==200 && q.op==Op::Logout))) syncOwner.forget();
  json::Value result;
  if (out.status == 409 && json::parse(response, result)) out.code = result["code"].asString();
  if (out.status != 200) return out;
  if (!json::parse(response, result)) {
    out.status = 0;
    out.failure = hal::net::kApiBadReply;
    return out;
  }
  if ((q.op == Op::Sync && q.action == "home") ||
      (q.op == Op::Social && (q.action == "play" || q.action == "status"))) {
    const auto scope = result["playScope"].asString();
    if (!credential.empty() && credential == hal::kv::getStr(key.c_str(), "") &&
        (scope == "off" || (scope.size() == 32 && scope.find_first_not_of("0123456789abcdef") == std::string::npos))) {
      if (scope != hal::kv::getStr(clock.c_str(), "")) hal::kv::setStr(clock.c_str(), scope.c_str());
      out.playScope = scope;
      if (q.play) out.playAck = result["playAck"].asString();
    }
  }
  out.nick = result["nick"].asString();
  out.owner = result["owner"].b;
  if(preferenceSync && out.status==200 && credential==hal::kv::getStr(key.c_str(),"")) {
    if(!out.owner || !volumes::game_pref::ownerName(out.nick)) {
      if(syncOwner.slot==slot) syncOwner.forget();
    } else {
      if(sendPreference && sentPreference.owner==out.nick) {
        volumes::RemotePreference incoming;
        if(result["gameStorageReset"].kind==json::Value::Bool && result["gameStorageReset"].b && !result.fields.count("gameStorage"))
          volumes::resetGamePolicyCursor(sentPreference);
        else if(readGamePreference(result["gameStorage"],incoming))
          volumes::reconcileGamePolicy(sentPreference,incoming);
      }
      if(syncOwner.slot!=slot || syncOwner.token!=credential || syncOwner.nick!=out.nick) {
        syncOwner.forget();syncOwner.slot=slot;syncOwner.token=credential;syncOwner.nick=out.nick;
      }
    }
  }
#ifdef ARCLET_FACTORY_SERIAL_INPUT
  if (homeSync && out.owner && result["needsFactorySerial"].b)
    wantsFactorySerial[slot] = credential;
#endif
  out.canCreate = result["canCreate"].b;
  out.capacity = int(result["capacity"].asNumber());
  out.unread = int(result["unread"].asNumber());
  if (q.op == Op::Sync || q.op == Op::ConsoleName) {
    out.value = result["value"].asString();
    if (!out.value.empty() && out.value.size() <= 48 && out.value != hal::kv::getStr("console_name", ""))
      hal::kv::setStr("console_name", out.value.c_str());
    if (q.op == Op::ConsoleName) return out;
  }
  if (q.op == Op::AwardArt) {
    out.operation = result["code"].asString();
    out.code = result["value"].asString();
    return out;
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
      if (q.action == "ticket" && out.ticket.size() != 64) return {};
      if (q.action=="instancePrepare" || q.action=="instanceJoin" || q.action=="instanceTransfer") {
        out.next = uint64_t(result["instance"]["id"].asNumber());
        return out;
      }
      if (q.action == "queueJoin" || q.action == "queuePoll" || q.action == "queueCancel") {
        const auto &queue = result["queue"];
        out.value = queue["ticket"].asString();
        out.operation = queue["state"].asString();
        if (!out.value.empty() && (out.value.size() != 64 ||
            out.value.find_first_not_of("0123456789abcdef") != std::string::npos)) return {};
      }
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
#ifdef ARCLET_TEST_SIGNER_HEX
    if (pullsTests && out.operation == "test" && out.owner && out.job &&
        !credential.empty() && credential == hal::kv::getStr(key.c_str(), "")) {
      const auto &permit = command["testPermit"];
      const double now = command["serverTime"].asNumber();
      if (permit.kind == json::Value::String && permit.str.size() == 360 &&
          now > 0 && now <= 9007199254740991.0 && double(uint64_t(now)) == now)
        out.test = std::make_shared<identity::TestCommand>(
            identity::TestCommand{permit.str, uint64_t(now), requestedUs});
    }
#endif
    if (q.op == Op::Sync && out.job && command.fields.count("storage_target")) {
      const auto target = command["storage_target"].asString();
      using Target = volumes::Destination;
      out.destination = target == "internal" ? Target::Internal : target == "sd" ? Target::SD : Target::Invalid;
      if (out.operation != "import" && out.operation != "install" && out.operation != "update") out.destination = Target::Invalid;
      if (out.operation == "import") {
        const double n = command["package_bytes"].asNumber();
        if (n > 0 && n <= 128.0 * 1024 * 1024 && double(uint32_t(n)) == n) out.packageBytes = uint32_t(n);
        else out.destination = Target::Invalid;
      }
    }
    // Runtime and artwork belong to the authenticated import job, not the
    // request. Reject explicit nulls, wrong types, partial pairs and unknown IDs.
    if (q.op == Op::Sync && out.owner && out.job && out.operation == "import" &&
        !credential.empty() && credential == hal::kv::getStr(key.c_str(), "")) {
      const auto hint = [&](const char *name, std::string_view &value) -> const std::string_view * {
        const auto it = command.fields.find(name);
        if (it == command.fields.end()) return nullptr;
        if (it->second.kind == json::Value::String) value = it->second.str;
        return &value;  // a present non-string is invalid, not a missing field
      };
      std::string_view format, runtime;
      const auto declared = imported::declared(hint("format", format), hint("runtime", runtime));
      if (imported::validId(declared, out.game)) {
        out.importRuntime = declared;
        const auto &icon = command["icon"];
        if (icon.kind == json::Value::String) out.importIcon = game_icon::decode(icon.str);
      }
    }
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
  if (token != hal::kv::getStr(key.c_str(), "")) hal::kv::setStr(clock.c_str(), "");
  hal::kv::setStr(key.c_str(), token.c_str());
  // Still return the one-time recovery key if NVS is full.
  if (hal::kv::getStr(key.c_str(), "") != token) out.status = 507;
  return out;
}
}  // namespace arclet::network
