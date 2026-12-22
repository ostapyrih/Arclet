#include <cassert>
#include <map>
#include "kernel/network.h"
#include "kernel/game_policy.h"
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
namespace arclet::devmode { static bool mode; bool on() { return mode; } }
namespace arclet::hal {
uint32_t random32() { return 123456; }
uint64_t micros64() { return 1000001; }
namespace kv {
std::string getStr(const char *k, const char *fallback) { return nvs.count(k) ? nvs.at(k) : fallback; }
int32_t getInt(const char *k,int32_t fallback){return nvs.count(k)?std::stoi(nvs[k]):fallback;}
bool failPrefWrites=false;
bool setStrConfirmed(const char *k,const char *v){if(failPrefWrites) return false;setStr(k,v);return true;}
void setStr(const char *k, const char *v) { nvs[k] = v; }
}
namespace net {
State state() { return connected ? State::Connected : State::Off; }
static bool clockSet = true;
bool timeValid() { return clockSet; }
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
void downloadPackage(const std::string &url, const std::string &body, identity::Reply &out,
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
  {  // no answer is not an HTTP status, and the screens can say why
    hal::net::clockSet = false;
    const auto early = call(0, Op::Me);
    assert(early.status == 0 && early.failure == hal::net::kApiNoTime);
    hal::net::clockSet = true;
    const auto good = answer;
    answer = "<html>";
    const auto broken = call(0, Op::Me);
    assert(broken.status == 0 && broken.failure == hal::net::kApiBadReply);
    answer = good;
  }
  {  // a refused sign-in says which player to use
    const auto good = answer;
    status = 409, answer = R"({"error":"conflict","code":"slot:2"})";
    const auto refused = network::runIdentity(0, q);
    assert(refused.status == 409 && refused.code == "slot:2" && nvs.at("aid_token") == a);
    status = 200, answer = good;
  }
  {  // a factory reset names the console, not a player
    const auto good = answer;
    answer = "{}";
    assert(call(0, Op::Reset).status == 200 && sent["device"].asString() == device);
    answer = good;
  }
  identity::Request sync(Op::Sync);
  sync.games = "\"snake\":123";
  sync.titles.emplace_back("snake", "Змійка \"Класика\"\\1");
  sync.available = 456;
  sync.hasStorage = true;
  using VolumeState = identity::StorageVolume::State;
  sync.internalStorage = {VolumeState::Mounted, 1024, 456};
  sync.sdStorage = {VolumeState::NeedsFormat, 0, 0};
  sync.job = 8;
  sync.outcome = "done";
  answer = R"({"command":{"id":9,"operation":"remove","game":"snake","nick":"Player2"}})";
  auto task = network::runIdentity(0, sync);
  assert(task.job == 9 && task.operation == "remove" && task.game == "snake");
  assert(sent["games"]["snake"].num == 123 && sent["free"].num == 456 && sent["job"].num == 8);
  assert(sent["storage"]["internal"]["free"].num == 456 && sent["storage"]["internal"]["total"].num == 1024);
  assert(sent["storage"]["sd"]["state"].str == "needs_format" && sent["storage"]["sd"]["free"].isNull());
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
  download.operation = "import";
  download.importRuntime = imported::Runtime::JavaMe;
  download.job = 9;
  assert(network::runIdentity(0,download).status == 200);
  assert(sent["token"].str == a && sent["job"].num == 9 && sent["device"].str == device);
  assert(endpoint.find("testlease") == std::string::npos);
  const std::string art = "fw" + std::string(340, 'A') + "=="; // one RGB332 pixel, then black
  auto importResponse = [&](const std::string &game, int job, const std::string &op, const std::string &icon,
                            bool owner = true, const std::string &pair = "") {
    return std::string(owner ? R"({"owner":true,)" : R"({"owner":false,)") + R"("command":{"game":")" + game +
           R"(","id":)" + std::to_string(job) + R"(,"operation":")" + op + R"(","cover":"ignored","icon":")" +
           icon + '"' + pair + "}}";
  };
  using imported::Runtime;
  const std::string explicitJava = R"(,"format":"j2p","runtime":"j2me")";
  using Dest = volumes::Destination;
  answer = importResponse(download.game, download.job, "import", "", true, R"(,"storage_target":"sd","package_bytes":8200)");
  devmode::mode = true;
  network::runIdentity(0, sync);
  assert(sent["devMode"].b);
  devmode::mode = false;
  auto placed=network::runIdentity(0,sync);
  assert(!sent.fields.count("devMode"));
  assert(placed.destination==Dest::SD && placed.packageBytes==8200 && endpoint.find("placement=1")!=std::string::npos);
  for (const char *bad : {R"(,"storage_target":"sd")", R"(,"storage_target":null,"package_bytes":5)", R"(,"storage_target":"other","package_bytes":5)", R"(,"storage_target":"sd","package_bytes":1.5)", R"(,"storage_target":"sd","package_bytes":134217729)"}) {
    answer = importResponse(download.game, download.job, "import", "", true, bad);
    assert(network::runIdentity(0,sync).destination==Dest::Invalid);
  }
  for (const std::string pair : {std::string{}, explicitJava}) {
    answer = importResponse(download.game, download.job, "import", art, true, pair);
    auto import = network::runIdentity(0, sync);
    assert(endpoint.find("&javaicon=1") != std::string::npos);
    assert(import.job == download.job && import.game == download.game && import.importRuntime == Runtime::JavaMe &&
           import.importIcon.size() == 256 && import.importIcon.front() == 127 && import.importIcon.back() == 0);
    download.importIcon = import.importIcon;
    assert(network::runIdentity(0, download).status == 200);
    assert(network::downloadIcon == import.importIcon && !sent.fields.count("icon") && !sent.fields.count("cover") &&
           !sent.fields.count("format") && !sent.fields.count("runtime"));
  }
  for (const char *pair : {R"(,"format":"j2p")", R"(,"runtime":"j2me")",
                           R"(,"format":"j2p","runtime":null)", R"(,"format":null,"runtime":null)",
                           R"(,"format":"j2p","runtime":"nes")", R"(,"format":"nes","runtime":"j2me")",
                           R"(,"format":"nes","runtime":"nes")", R"(,"format":"","runtime":"")"}) {
    answer = importResponse(download.game, download.job, "import", art, true, pair);
    const auto got = network::runIdentity(0, sync);
    assert(got.importRuntime == Runtime::Unknown && got.importIcon.empty());
  }
  for (const auto &bad : {importResponse("native", 9, "import", art), importResponse("java-123", 9, "import", art),
                          importResponse(download.game, 0, "import", art), importResponse(download.game, 9, "test", art),
                          importResponse(download.game, 9, "import", art, false)}) {
    answer = bad;
    const auto got = network::runIdentity(0, sync);
    assert(got.importRuntime == Runtime::Unknown && got.importIcon.empty());
  }
  for (const auto &bad : {importResponse(download.game, 9, "import", "AA=="),
                          importResponse(download.game, 9, "import", art + "A"), importResponse(download.game, 9, "import", "")}) {
    answer = bad;
    const auto got = network::runIdentity(0, sync);
    assert(got.importRuntime == Runtime::JavaMe && got.importIcon.empty());
  }
  download.importIcon.clear();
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
  // Discover the actual owner before sending preference data. Old firmware's
  // SD choice seeds the device policy; the signed-in owner alone may sync it.
  using GP=volumes::GamePolicy;
  nvs["sd_games"]="1";
  auto prefSync=[&](int ownerSlot,const std::string &reply) { answer=reply;return network::runIdentity(ownerSlot,sync); };
  auto canonical=[](std::string value) {
    return R"({"owner":true,"nick":"StoreOwner","gameStorage":)" + value + "}";
  };
  sync.action="home";
  const auto r1=canonical(R"({"policy":"sd","revision":4294967299})");
  prefSync(0,R"({"owner":true,"nick":"StoreOwner"})");
  prefSync(0,r1);
  assert(sent["gameStorage"]["policy"].str=="sd" && !sent["gameStorage"]["dirty"].b);
  assert(endpoint.find("gameprefs=1")!=std::string::npos && volumes::gamePolicy()==GP::SD);
  auto r2=canonical(R"({"policy":"sd","revision":4294967299,"pending":{"policy":"ask","revision":4294967300}})");
  prefSync(1,r2);
  assert(!sent.fields.count("gameStorage") && volumes::gamePolicy()==GP::SD);
  // Guest truthfully reports not-owner; even a policy object must be ignored.
  prefSync(1,R"({"owner":false,"nick":"Player2","gameStorage":{"policy":"internal","revision":4294967301}})");
  prefSync(0,R"({"owner":true,"nick":"StoreOwner"})");
  hal::kv::failPrefWrites=true;
  prefSync(0,r2);
  assert(volumes::gamePolicy()==GP::SD && !sent["gameStorage"].fields.count("ackRevision"));
  // A failed persistence attempt cannot be reported as applied.
  prefSync(0,r2);assert(!sent.fields.count("gameStorage"));
  hal::kv::failPrefWrites=false;
  prefSync(0,r2);assert(volumes::gamePolicy()==GP::Ask);
  // Simulate process restart: desired setting and ACK are read together off NVS.
  volumes::game_pref::loaded=false; volumes::game_pref::current={};
  prefSync(0,r2);assert(sent["gameStorage"]["ackRevision"].num==4294967300.);
  prefSync(0,canonical(R"({"policy":"ask","revision":4294967300})"));
  assert(volumes::setGamePolicy(GP::Internal));
  prefSync(0,canonical(R"({"policy":"sd","revision":4294967301,"conflict":true})"));
  assert(sent["gameStorage"]["dirty"].b && volumes::gamePolicy()==GP::Internal && volumes::gamePolicyConflict());
  prefSync(0,r2);assert(!sent.fields.count("gameStorage"));
  assert(volumes::setGamePolicy(GP::Internal));
  prefSync(0,canonical(R"({"policy":"internal","revision":4294967302})"));
  assert(sent["gameStorage"]["baseRevision"].num==4294967301. && !volumes::gamePolicyConflict());
  prefSync(0,R"({"owner":true,"nick":"StoreOwner","gameStorageReset":true})");
  prefSync(0,R"({"owner":true,"nick":"StoreOwner"})");
  assert(sent["gameStorage"]["baseRevision"].num==0 && !sent["gameStorage"]["dirty"].b && volumes::gamePolicy()==GP::Internal);
  assert(nvs.at("sd_games")=="1"); // never destroy the OTA downgrade/migration source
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
