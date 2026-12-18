#include <cassert>
#include <map>
#include "kernel/network.h"
#include "kernel/json.h"
#include "hal/net.h"
#include "hal/storage.h"

#ifdef ARCLET_TEST_EFUSE
#include "esp_mac.h"
static uint8_t efuse[6] = {0x24,0x6f,0x28,0xa1,0xb2,0xc3};
static unsigned efuseReads = 0;
static int efuseResult = ESP_OK;
int esp_efuse_mac_get_default(uint8_t *mac) {
  ++efuseReads;
  for (int i = 0; i < 6; ++i) mac[i] = efuse[i];
  return efuseResult;
}
#endif

static std::map<std::string,std::string> nvs;
static arclet::json::Value sent;
static std::string endpoint;
static int status = 200;
static std::string answer;
static bool connected = true;
namespace arclet::hal {
uint32_t random32() { return 123456; }
uint64_t micros64() { return 1000001; }
namespace kv {
std::string getStr(const char *k, const char *fallback) { return nvs.count(k) ? nvs.at(k) : fallback; }
void setStr(const char *k, const char *v) { nvs[k] = v; }
}
namespace net {
State state() { return connected ? State::Connected : State::Off; }
bool timeValid() { return true; }
int postJson(const char *url, const std::string &body, std::string &response, size_t responseLimit) {
  assert(std::string(url).find("https://") == 0);
  endpoint = url;
  assert(json::parse(body, sent));
  if (sent["action"].str == "cloudPart") assert(responseLimit >= answer.size());
  else if (endpoint.find("&javaicon=1") != std::string::npos) assert(responseLimit >= 1200);
  else assert(responseLimit == 0);
  response = answer;
  return status;
}
}
}

namespace arclet::network {
static std::vector<uint8_t> downloadIcon;
void downloadJava(const std::string &url, const std::string &body, identity::Reply &out,
                  const std::vector<uint8_t> &icon) {
  downloadIcon = icon;
  endpoint = url;
  assert(url.find("/api/v1/id/package") != std::string::npos);
  assert(json::parse(body, sent));
  out.status = 200;
}
}

int main() {
  using namespace arclet;
  using identity::Op;
  auto call = [](int slot, Op op) { return network::runIdentity(slot,identity::Request(op)); };
  identity::Request q(Op::Register);
  q.nick = "Player1";
  q.password = "pass\\word\"123";
  q.email = "player@example.org";
  std::string a(64, 'a'), b(64, 'b');
  answer = "{\"nick\":\"Player1\",\"owner\":true,\"token\":\"" + a + "\"}";
  auto first = network::runIdentity(0,q);
  assert(first.owner && first.nick == q.nick && sent["password"].asString() == q.password);
  auto device = sent["device"].asString();
  assert(device.size() == 64 && nvs.at("aid_token") == a);
  answer = "{\"nick\":\"Player2\",\"token\":\"" + b + "\"}";
  assert(!call(1, Op::Finish).owner && nvs.at("aid_token2") == b);
  assert(sent["device"].asString() == device && sent["slot"].asNumber() == 1);
  identity::Request sync(Op::Sync);
  sync.games = "\"snake\":123";
  sync.titles.emplace_back("snake", "Змійка \"Класика\"\\1");
  sync.available = 456;
  sync.job = 8;
  sync.outcome = "done";
  answer = R"({"command":{"id":9,"operation":"remove","game":"snake","nick":"Player2"}})";
  auto task = network::runIdentity(0, sync);
  assert(task.job == 9 && task.operation == "remove" && task.game == "snake");
  assert(sent["games"]["snake"].num == 123 && sent["free"].num == 456 && sent["job"].num == 8);
  assert(sent["titles"]["snake"].str == sync.titles.front().second);
  assert(sent["token"].str == a && nvs.at("aid_token") == a);
  sync.action = "home";
  sync.award = {"snake", "win", "Five", 5, 2, true};
  answer = R"({"value":"Arclet 1","next":4,"award":{"game":"snake","code":"win","title":"Five","goal":5,"progress":4}})";
  auto progress = network::runIdentity(0, sync);
  assert(sent["pull"].b && sent["award"]["progress"].num == 2);
  assert(progress.next == 4 && progress.award.valid() && progress.award.progress == 4);
  assert(nvs.at("console_name") == "Arclet 1");
  // Ordinary home sync negotiates the field, so older APIs and newer
  // guests both receive the same payload they did before.
  assert(sent["factoryMac"].asString().empty());
  answer = R"({"owner":true,"needsFactorySerial":true})";
  network::runIdentity(0, sync);
  assert(sent["factoryMac"].asString().empty());
  answer = R"({"owner":false,"needsFactorySerial":true})";
  network::runIdentity(1, sync);
  assert(sent["factoryMac"].asString().empty());
  network::runIdentity(1, sync);
  assert(sent["factoryMac"].asString().empty());
  answer = R"({"owner":true})";
  network::runIdentity(0, sync);
#if defined(ARCLET_TEST_EFUSE) && !defined(ARCLET_STUDIO_QEMU)
  assert(sent["factoryMac"].asString() == "246f28a1b2c3" && efuseReads == 1);
#else
  assert(sent["factoryMac"].asString().empty());
#endif
  network::runIdentity(0, sync);
  assert(sent["factoryMac"].asString().empty());
  answer = R"({"owner":true,"needsFactorySerial":true})";
  network::runIdentity(0, sync);
  nvs["aid_token"] = std::string(64, 'd');
  network::runIdentity(0, sync);
  assert(sent["factoryMac"].asString().empty());
  nvs["aid_token"] = a;
#ifdef ARCLET_TEST_EFUSE
  // Neither erased eFuse, invalid bit, nor driver error may leave the device.
  efuse[0] = 0x25;
  network::runIdentity(0, sync);
  network::runIdentity(0, sync);
  assert(sent["factoryMac"].asString().empty());
  for (auto &byte : efuse) byte = 0;
  network::runIdentity(0, sync);
  assert(sent["factoryMac"].asString().empty());
  efuse[0] = 0x24;
  efuseResult = -1;
  network::runIdentity(0, sync);
  assert(sent["factoryMac"].asString().empty());
#ifdef ARCLET_STUDIO_QEMU
  assert(efuseReads == 0);
#endif
#endif
  const std::string scope(32,'d'), session(32,'e');
  answer = "{\"playScope\":\"" + scope + "\"}";
  assert(network::runIdentity(0,sync).playScope == scope && nvs.at("aid_clock") == scope);
  sync.play = std::make_shared<identity::PlayReport>(
      identity::PlayReport{"snake",scope,session,256,0});
  answer = "{\"playScope\":\"" + scope + "\",\"playAck\":\"" + session + "\"}";
  const auto timed = network::runIdentity(0,sync);
  assert(timed.playAck==session && sent["play"]["session"].str==session &&
         sent["play"]["scope"].str==scope && sent["play"]["game"].str=="snake" &&
         sent["play"]["version"].num==256 && sent["play"]["minutes"].num==0);
  sync.action.clear();
  assert(network::runIdentity(0,sync).playAck.empty() && sent["play"]["session"].str.empty());
  sync.action="home";
  sync.play.reset();
  identity::Request presence(Op::Social);
  presence.action="status";
  presence.text="invisible";
  answer=R"({"playScope":"off"})";
  assert(network::runIdentity(0,presence).playScope=="off" && nvs.at("aid_clock")=="off");
  identity::Request rename(Op::ConsoleName);
  rename.action = "rename";
  rename.text = "Моя консоль";
  answer = R"({"owner":true,"value":"Моя консоль"})";
  auto renamed = network::runIdentity(0, rename);
  assert(endpoint.find("/api/v1/id/console-name") != std::string::npos);
  assert(sent["action"].str == "rename" && sent["text"].str == rename.text && sent["token"].str == a);
  assert(renamed.owner && renamed.value == rename.text && nvs.at("console_name") == rename.text);
  answer = "{}";
  network::runIdentity(0, sync);
  assert(nvs.at("console_name") == rename.text);
  answer = R"({"owner":true,"items":[{"nick":"Player2"}]})";
  assert(call(0,Op::Links).items.at(0).nick == "Player2");
  identity::Request lobby(Op::Lobby);
  lobby.action = "join";
  lobby.game = "snake";
  lobby.version = 256;
  lobby.code = "abc12345";
  answer = R"({"nick":"Player","lobby":{"code":"abc12345","version":256,"game":"snake","host":false,"started":false},"items":[{"id":2,"nick":"Player","state":"waiting"}]})";
  auto room = network::runIdentity(0, lobby);
  assert(room.code == lobby.code && room.version == 256 && room.game == "snake" && !room.started);
  assert(sent["game"].str == "snake" && sent["code"].str == lobby.code && sent["version"].num == 256);
  assert(room.items.at(0).state == "waiting" && sent["token"].str == a);
  lobby.action = "ticket";
  answer = "{\"lobby\":{\"started\":true},\"ticket\":\"" + std::string(64, 'c') + "\"}";
  auto access = network::runIdentity(0, lobby);
  assert(access.started && access.ticket == std::string(64,'c') && nvs.at("aid_token") == a);
  lobby.action="gameRPC";
  lobby.detail="slot";
  lobby.sessionLimit=1;
  lobby.sessionFlags=1;
  lobby.job=3;
  lobby.operation="01ef";
  answer=R"({"next":4,"value":"01ef","code":"0123456789ab"})";
  auto result=network::runIdentity(0,lobby);
  assert(result.next==4 && result.value=="01ef" && result.code=="0123456789ab");
  assert(sent["public"].b && sent["job"].num==3 && sent["detail"].str=="slot");
  identity::Request runtime(Op::Lobby);
  runtime.game = "multiplayer-canary";
  runtime.version = 256;
  runtime.text = "pilot";
  runtime.detail = "-128,-128";
  answer = R"({"instance":{"id":37,"state":"ready"}})";
  for (const char *action : {"instancePrepare", "instanceJoin", "instanceTransfer"}) {
    runtime.action = action;
    if (runtime.action == "instanceTransfer") runtime.code = "0123456789ab";
    const auto admission = network::runIdentity(0, runtime);
    assert(sent["detail"].str == runtime.detail && sent["text"].str == runtime.text);
    assert(sent["action"].str == action && sent["code"].str == runtime.code);
    assert(sent["limit"].asNumber() == 0 && admission.status == 200 && admission.next == 37);
  }
  identity::Request cloudPart(Op::Lobby);
  cloudPart.game = "snake";
  cloudPart.action = "cloudPart";
  cloudPart.job = 5;
  cloudPart.cursor = identity::kCloudChunkBytes;
  std::string chunk(2 * identity::kCloudChunkBytes, 'a');
  answer = "{\"value\":\"" + chunk + "\"}";
  assert(network::runIdentity(0, cloudPart).value == chunk);
  assert(sent["cursor"].num == identity::kCloudChunkBytes && sent["job"].num == 5);
  identity::Request download(Op::Package);
  download.game = "java-12345678";
  download.job = 9;
  assert(network::runIdentity(0,download).status == 200);
  assert(sent["token"].str == a && sent["job"].num == 9 && sent["device"].str == device);
  assert(endpoint.find("testlease") == std::string::npos);
  const std::string art = "fw" + std::string(340, 'A') + "=="; // one RGB332 pixel, then black
  auto javaResponse = [&](const std::string &game, int job, const std::string &op, const std::string &icon, bool owner = true) {
    return std::string(owner ? "{\"owner\":true," : "{\"owner\":false,") + "\"command\":{\"game\":\"" + game + "\",\"id\":" + std::to_string(job) +
           ",\"operation\":\"" + op + "\",\"cover\":\"ignored\",\"icon\":\"" + icon + "\"}}";
  };
  answer = javaResponse(download.game, download.job, "import", art);
  auto import = network::runIdentity(0, sync);
  assert(endpoint.find("&javaicon=1") != std::string::npos);
  assert(import.job == download.job && import.game == download.game && import.javaIcon.size() == 256 &&
         import.javaIcon.front() == 127 && import.javaIcon.back() == 0);
  download.javaIcon = import.javaIcon;
  assert(network::runIdentity(0, download).status == 200);
  assert(network::downloadIcon == import.javaIcon && sent["icon"].asString().empty() &&
         sent["cover"].asString().empty()); // local metadata doesn't travel in the request
  for (const auto &bad : {javaResponse("native", 9, "import", art), javaResponse(download.game, 0, "import", art),
                          javaResponse(download.game, 9, "test", art), javaResponse(download.game, 9, "import", "AA=="),
                          javaResponse(download.game, 9, "import", art, false),
                          javaResponse(download.game, 9, "import", art + "A"), javaResponse(download.game, 9, "import", "")}) {
    answer = bad;
    assert(network::runIdentity(0, sync).javaIcon.empty());
  }
  download.javaIcon.clear();
  answer = R"({"owner":true,"command":{"id":12,"operation":"test","game":"snake","serverTime":1797415200,"testPermit":")"
      + std::string(360,'b') + "\"}}";
  auto offer = network::runIdentity(0, sync);
  download.operation = "test";
  download.game = "snake";
#ifdef ARCLET_TEST_SIGNER_HEX
  assert(endpoint.find("sync?java=1&tests=1&testlease=1") != std::string::npos);
  assert(offer.test && offer.test->permit.size()==360 && offer.test->serverTime==1797415200 &&
         offer.test->requestedUs==1000001);
  assert(network::runIdentity(0, download).status == 200);
  assert(endpoint.find("package?testlease=1") != std::string::npos);
  answer.replace(answer.find("1797415200"),10,"0");
  assert(!network::runIdentity(0, sync).test);
#else
  assert(endpoint.find("&tests=") == std::string::npos && !offer.test);
  assert(network::runIdentity(0, download).status == 0);
#endif
  identity::Request chat(Op::Social);
  chat.nick = "Player2";
  chat.action = "history";
  chat.cursor = 9;
  answer = R"({"unread":2,"next":5,"items":[{"id":8,"nick":"Player2","text":"Привіт 👋"}]})";
  auto page = network::runIdentity(0, chat);
  assert(page.unread == 2 && page.next == 5 && page.items.at(0).text == "Привіт 👋");
  assert(sent["cursor"].num == 9 && sent["action"].str == "history" && sent["token"].str == a);
  assert(nvs.at("aid_token2") == b && nvs.at("aid_token") == a);
  status = 503;
  call(0,Op::Me);
  assert(sent["token"].asString() == a && nvs.at("aid_token") == a);
  status = 401;
  call(1,Op::Me);
  assert(sent["token"].asString() == b && nvs.at("aid_token2").empty() && nvs.at("aid_token") == a);
  connected = false;
  assert(call(0,Op::Logout).status == 0 && nvs.at("aid_token") == a);
  connected = true;
  status = 200;
  answer = "{}";
  assert(call(0,Op::Logout).status==200 && nvs.at("aid_token").empty() && nvs.at("aid_clock").empty());
  puts("ok   Arclet ID request encoding, device identity, per-profile storage, offline and revocation");
}
