#include "kernel/network.cpp"
#include "kernel/loader/flash_module.h"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <sys/resource.h>

using namespace arclet;
namespace fs = std::filesystem;
static fs::path fixtures;
static uint32_t gets = 0, catalogRequests = 0;
static std::string configuredCatalog;
static bool dependencyScenario=false;
static bool checkPriority=false, checkAuto=false, interrupted=false;
enum class Reply { Good, Truncated, Excess, Corrupted, Untrusted, BadResource, RenameError, CardRemoved, BadIndex, WrongVersion };
static Reply reply;
constexpr const char *kPath = "/games/big.arc";
constexpr uint32_t kPayload = TEST_PACKAGE_BYTES;

class Disk final : public hal::Fs {
 public:
  bool online = true, writable = true;
  uint64_t free = 2ull*kPayload + 8192;
  fs::path root;
  fs::path file(const char *p) { return root / (p + 1); }
  bool mounted() override { return online; }
  bool exists(const char *p) override { return online && fs::exists(file(p)); }
  bool read(const char *, std::vector<uint8_t> &) override { assert(false && "package must stream"); return false; }
  int32_t readAt(const char *, uint32_t, void *, uint32_t) override { return -1; }
  bool writeAtomic(const char *, const void *, size_t) override { return false; }
  FILE *openStage(const char *p) override {
    assert(online);
    if (!writable) return nullptr;
    if (reply == Reply::CardRemoved && root.filename() == "sd") { online = false; return nullptr; }
    return fopen(file(p).c_str(), "w+b");
  }
  FILE *openRead(const char *p) override { return online ? fopen(file(p).c_str(), "rb") : nullptr; }
  bool writeStreamAtomic(const char *, size_t, Source, void *) override { return false; }
  bool renameFile(const char *from, const char *to) override {
    if (!dependencyScenario && fs::file_size(file(from))==kPayload) assert(network::status().job_progress==99);
    if (reply == Reply::RenameError) return false;
    if (dependencyScenario) free -= fs::file_size(file(from));
    fs::rename(file(from), file(to));
    return true;
  }
  bool remove(const char *p) override { return online && fs::remove(file(p)); }
  void mkdir(const char *p) override { if (online) fs::create_directories(file(p)); }
  std::vector<Entry> list(const char *) override { return {}; }
  uint64_t usedBytes() override { return 0; }
  uint64_t totalBytes() override { return free; }
};

static Disk internal, sd;
namespace arclet::hal {
struct Sem {};
Fs &fsStorage() { return internal; }
Fs &fsCard() { return sd; }
bool semTake(Sem *, uint32_t) { return true; }
void semGive(Sem *) {}
void log(const char *, ...) {}
uint32_t millis() { return 1; }
void delayMs(uint32_t) {}
Arch arch() { return kArchXtensaEsp32; }
MemInfo memInfo() { return {64u*1024,64u*1024,64u*1024,0}; }
void *allocExec(size_t n) { assert(n < 4096); return malloc(n); }
void *allocData(size_t n) { assert(n < 4096); return malloc(n); }
void freeExec(void *p) { free(p); }
void freeMem(void *p) { free(p); }
void writeExec(void *d, const void *s, size_t n) { memcpy(d,s,n); }
uint32_t readExecWord(const void *p) { uint32_t n; memcpy(&n,p,sizeof n); return n; }
namespace ota {
bool spareAcquire() { assert(false && "streamed resources must not use the OTA slot"); return false; }
void spareRelease() {}
uint32_t slotSize() { return 0; }
const void *spareMapRuntime(uint32_t, size_t, bool) { return nullptr; }
bool spareReplaceSector(uint32_t, const void *) { return false; }
}
namespace kv {
int32_t getInt(const char *, int32_t fallback) { return fallback; }
std::string getStr(const char *key, const char *fallback) {
  return !strcmp(key,"store_url") && !configuredCatalog.empty() ? configuredCatalog : fallback;
}
void setStr(const char *key, const char *value) {
  assert(!strcmp(key,"store_url"));
  configuredCatalog=value;
}
bool setStrConfirmed(const char *, const char *) { return true; }
}
namespace net {
State state() { return State::Connected; }
bool timeValid() { return true; }
void timeSync() {}
int httpGet(const char *url, Sink sink, void *user, int32_t *, bool) {
  ++gets;
  if (dependencyScenario) {
    const char *name = strstr(url,"/games/renderer.arc") ? "renderer.arc" :
                       strstr(url,"/games/game3d.arc") ? "game3d.arc" : nullptr;
    assert(name);
    std::ifstream in(fixtures / name, std::ios::binary);
    uint8_t bytes[2048];
    while (in.read((char*)bytes, sizeof bytes) || in.gcount())
      if (!sink(user,bytes,size_t(in.gcount()))) return -6;
    assert(in.eof());
    return 200;
  }
  assert(strstr(url, "/games/big-0.1.0.arc") != nullptr);
  const char *file = reply == Reply::BadResource ? "bad-resource.arc" : "publisher/games/big-0.1.0.arc";
  auto *f = fopen((fixtures / file).c_str(),"rb");
  assert(f);
  uint8_t bytes[2048];
  uint64_t sent = 0;
  while (const size_t n = fread(bytes,1,sizeof bytes,f)) {
    if (reply == Reply::Truncated && sent >= 4096) { fclose(f); return -5; }
    // Same transport fault, two catalog fixtures: either checksum mismatch or
    // checksum matches these bytes and the real package verifier rejects them.
    if ((reply == Reply::Corrupted || reply == Reply::Untrusted) && sent+n == kPayload)
      bytes[n-1] ^= 1;
    sent += n;
    if (!sink(user,bytes,n)) { fclose(f); return -6; }
  }
  fclose(f);
  if (sent==kPayload) assert(network::status().job_progress==80);
  const uint8_t extra = 0;
  if (reply == Reply::Excess) {
    assert(!sink(user,&extra,1));
    return -6;
  }
  return 200;
}
static std::string fixture(const char *name) {
  std::ifstream in(fixtures / std::string(name),std::ios::binary);
  assert(in.good());
  return {std::istreambuf_iterator<char>(in), {}};
}
GetPairStatus httpGetPair(const GetRequest &first, const GetRequest &second) {
  assert(strstr(first.url, "/v1/") != nullptr);
  ++catalogRequests;
  const bool index=strstr(first.url,"index.json") != nullptr;
  std::string type = index ? (reply == Reply::WrongVersion ? "capped-v1-index" : "index") :
                     reply == Reply::Untrusted ? "bad-sig" :
                     reply == Reply::BadResource ? "bad-resource" : "detail";
  if (dependencyScenario && !index)
    type = strstr(first.url, "system.json") ? "dep-system" : "dep-game";
  auto a=fixture((type+".json").c_str());
  auto b=fixture((type+".json.sig").c_str());
  if (index && reply==Reply::BadIndex) b.back()^=1;
  return {first.sink(first.ctx,(const uint8_t*)a.data(),a.size()) ? 200 : 422,
          second.sink(second.ctx,(const uint8_t*)b.data(),b.size()) ? 200 : 422};
}
} // namespace net
} // namespace arclet::hal

namespace arclet::caps {
uint32_t hardware() { return 0; }
loader::Console console() {
  loader::Console c;
  c.arch=uint8_t(hal::arch()); c.os=loader::systemVersion();
  c.interface=+[](uint16_t) { return uint16_t(ARC_VERSION(1,0)); };
  c.panel=ARC_PANEL_MONO; c.width=128; c.height=64; c.formats=0xff; c.buttons=0xffff; c.hardware=0xffffffff;
  return c;
}
}
namespace arclet::j2me_host { uint32_t spareOccupied() { return 0; } }

namespace arclet::library {
void cacheIcon(const std::string &, const std::string &) {}
}

// A healthy independent Store, with the background readiness reply held until
// the user presses Install. Use the actual dispatcher on both iterations.
namespace arclet::hal {
uint64_t micros64() {return uint64_t(millis())*1000;}
void reboot() {std::abort();}
CardState cardState() {return CardState::Unavailable;}
namespace ota {
bool begin(uint32_t) {std::abort();}
bool write(const uint8_t*,size_t) {std::abort();}
bool end() {std::abort();}
void abort() {std::abort();}
bool activate() {std::abort();}
}
namespace net {
int backgroundGet(const char *url,Sink,void*,bool (*yield)(),bool follow) {
  assert(checkPriority && !interrupted && !yield());
  assert(follow==checkAuto);
  if (!checkAuto) assert(std::string(url)==ARCLET_NETWORK_URL "/api/v1/status");
  else assert(std::string(url)==network::updateUrl());
  network::storeInstall("big",volumes::Destination::DeviceDefault);
  assert(yield()); interrupted=true; return kYieldToForeground;
}
void stop() {std::abort();}
void connect(const char*,const char*,bool) {std::abort();}
std::vector<Seen> scan(){std::abort();}
State poll() {return State::Connected;}
std::string ip() {return "192.0.2.1";}
cloud_database::Response cloudDatabaseHttp(const cloud_database::Request&,char*,size_t,bool(*)(void*),void*) {std::abort();}
}
}
namespace arclet::network {
identity::Reply runIdentity(int,const identity::Request&) {std::abort();}
}
using Dest = volumes::Destination;
static void run(Dest dest, Reply mode, const char *error, bool downloaded) {
  reply=mode;
  gets=catalogRequests=0;
  network::storeInstall("big", dest);  // the public entry used by the Store and ID
  assert(network::status().job==network::Job::Downloading);
  // Drain this job on the real worker; no device/OTA or unrelated sync jobs.
  std::string id;
  id.swap(network::g_want_game);
  network::doInstallGame(id, network::g_game_destination);
  const auto st=network::status();
  if (error && st.job_error != error) fprintf(stderr,"unexpected: %s vs %s\n",st.job_error.c_str(),error);
  assert(st.job_id=="big");
  assert(error ? st.job==network::Job::Failed && st.job_error==error
               : st.job==network::Job::Installed && st.job_progress==100);
  assert(gets==unsigned(downloaded));
  assert(!internal.exists(network::kGameStage) && !sd.exists(network::kGameStage));
}
static void placeholder(Disk &volume) { std::ofstream(volume.file(kPath),std::ios::binary) << "old game"; }
static void checkPlaceholder(Disk &volume) {
  std::ifstream in(volume.file(kPath),std::ios::binary);
  const std::string text{std::istreambuf_iterator<char>(in), {}};
  assert(text=="old game");
}
int main(int argc, char **argv) {
  assert(argc==2 || argc==3);
#if defined(__linux__)
  // Applies after exec: the signed package cannot fit in process memory.
  constexpr rlim_t cap=32u*1024*1024;
  rlimit budget{cap,cap};
  if (argc == 2) assert(!setrlimit(RLIMIT_AS,&budget)); // QEMU itself maps its host translation cache
#endif
  fixtures=argv[1];
  internal.root=fixtures/"internal"; sd.root=fixtures/"sd";
  internal.mkdir("/games"); sd.mkdir("/games");
  hal::Sem mutex;
  network::g_lock=&mutex;
  const auto read=[](const char *name){
    std::ifstream in(fixtures / name,std::ios::binary);
    assert(in.good());
    return std::string{std::istreambuf_iterator<char>(in), {}};
  };
  const auto sig=[&](const std::string &name) {
    const auto text=read((name+".json.sig").c_str());
    return std::vector<uint8_t>(text.begin(),text.end());
  };
  store::Index idx;
  using Check=store::Check;
  assert(store::parseIndex(read("index.json"),sig("index"),idx)==Check::Ok);
  for (const std::string name : {"old-v1-index", "capped-v1-index", "old-v2-index", "wrong-schema", "non-text-schema"}) {
    store::Index rejected;
    assert(store::parseIndex(read((name+".json").c_str()),sig(name),rejected)==Check::BadCatalog);
    assert(rejected.revision.empty());
  }
  store::Catalog wrongPage;
  store::Entry wrongDetail;
  assert(store::parsePage(read("old-v2-page.json"),sig("old-v2-page"),idx,1,wrongPage,1)==Check::BadCatalog);
  assert(store::parseDetail(read("old-v2-detail.json"),sig("old-v2-detail"),idx,"big",wrongDetail,1)==Check::BadCatalog);
  for (const std::string name : {"page", "page-limit", "page-over"}) {
    const bool good=name!="page-over";
    store::Catalog cat;
    assert(store::parsePage(read((name+".json").c_str()),sig(name),idx,1,cat,1)==(good?Check::Ok:Check::BadCatalog));
    if(good) assert(cat.games[0].size==(name=="page" ? kPayload : INT32_MAX));
  }
  for(const std::string name : {"detail","detail-limit","detail-over","detail-overflow","detail-fraction",
                                "detail-negative","detail-zero","detail-string","detail-kind",
                                "arch-ok","arch-limit","arch-over"}) {
    const bool good=name=="detail" || name=="arch-ok" || name=="detail-limit" || name=="arch-limit";
    store::Entry e;
    assert(store::parseDetail(read((name+".json").c_str()),sig(name),idx,"big",e,1)==(good?Check::Ok:Check::BadCatalog));
    if(good) assert(e.size==(name=="detail" || name=="arch-ok" ? kPayload : INT32_MAX));
  }
  for(const std::string kind : {"system","driver"}) {
    for(const std::string suffix : {"", "-over", "-variant-over"}) {
      const std::string name=kind+suffix;
      store::Catalog c;
      assert(store::parseSystem(read((name+".json").c_str()),sig(name),idx,c,1)==Check::Ok);
      assert(c.games[0].size==(suffix.empty() ? 15999999u : 16000000u));
    }
  }
  // Check storage values independently from the JSON cap, with a large
  // enough SD volume that capacity can reach the signed offset boundary.
  store::Entry maxFile;
  maxFile.size=INT32_MAX;
  sd.free=uint64_t(INT32_MAX)+8191;
  assert(store::packageCapacity(maxFile,sd)=="need:1");
  ++sd.free;
  assert(store::packageCapacity(maxFile,sd).empty());
  ++maxFile.size;
  assert(store::packageCapacity(maxFile,sd)=="package exceeds file offset range");
  maxFile.size=16000000u;
  maxFile.system=true;
  assert(store::packageCapacity(maxFile,sd).empty());
  maxFile.system=false; maxFile.driver=true;
  assert(store::packageCapacity(maxFile,sd).empty());
  assert(network::storeUrl().find("/v1/index.json")!=std::string::npos);
  for (const char *oldUrl : {"https://fixture.invalid/v2/index.json", "https://fixture.invalid/catalog.json"}) {
    network::setStoreUrl(oldUrl);
    run(Dest::SD,Reply::Good,"not in the catalog",false);
    assert(catalogRequests==0); // refuse retired endpoints, never probe another
  }
  network::setStoreUrl("https://fixture.invalid/v1/index.json");
  assert(network::storeAsset(network::storeUrl(),"https://fixture.invalid/package.arc"));
  for (const char *unexpected : {"https://other.invalid/pkg.arc","https://fixture.invalid/../pkg.arc",
                                  "https://fixture.invalid/%2e%2e/pkg.arc","https://fixture.invalid/pkg.arc?x=1"})
    assert(!network::storeAsset(network::storeUrl(),unexpected));
  for (auto mode : {Reply::BadIndex, Reply::WrongVersion}) {
    run(Dest::SD,mode,"not in the catalog",false);
    assert(catalogRequests==1); // only this index, no second attempt on legacy catalog
  }
  // Populate a legitimate detail, then force a bad signed refresh. No queue or
  // detail path may still install from the earlier verified entry afterward.
  reply=Reply::Good;
  auto previous=std::make_shared<store::Entry>();
  assert(network::fetchDetail("big",*previous));
  network::edit([&](network::Status &s){ s.detail=s.remote_detail=previous; });
  reply=Reply::WrongVersion;
  network::doStore(0,0);
  assert(!network::status().detail && !network::status().remote_detail);
  run(Dest::SD,Reply::WrongVersion,"not in the catalog",false);
  assert(catalogRequests==1);
  run(Dest::DeviceDefault,Reply::Good,nullptr,true);
  assert(!internal.exists(kPath) && fs::file_size(sd.file(kPath))==kPayload);
  assert(sd.remove(kPath));
  printf("PASS fresh automatic SD install: %u bytes\n", kPayload);
  sd.free=kPayload; internal.free=kPayload;
  const std::string freshNoSpace="Need "+std::to_string(kPayload+8192)+" B; SD: "+
      std::to_string(kPayload)+" B free; Flash: "+std::to_string(kPayload)+" B free";
  run(Dest::DeviceDefault,Reply::Good,freshNoSpace.c_str(),false);
  assert(!internal.exists(kPath) && !sd.exists(kPath));
  internal.free=sd.free=2ull*kPayload+8192;
  sd.online=false;
  run(Dest::DeviceDefault,Reply::Good,nullptr,true);
  assert(fs::file_size(internal.file(kPath))==kPayload && !sd.exists(kPath));
  assert(internal.remove(kPath));
  printf("PASS automatic Flash install without SD: %u bytes\n", kPayload);
  sd.online=true; sd.writable=false;
  run(Dest::DeviceDefault,Reply::Good,nullptr,true);
  assert(fs::file_size(internal.file(kPath))==kPayload && !sd.exists(kPath));
  assert(internal.remove(kPath)); sd.writable=true;
  printf("PASS read-only SD falls back to Flash before download\n");
  sd.online=false;
  run(Dest::SD,Reply::Good,"SD unavailable",false);
  sd.online=true;
  sd.free=kPayload+8191;
  run(Dest::SD,Reply::Good,"need:1",false);
  sd.free=kPayload+8192; // exact reserve threshold
  placeholder(internal);
  assert(volumes::setGamePolicy(volumes::GamePolicy::SD));
  internal.free=kPayload; sd.free=kPayload;
  const std::string noSpace="Need "+std::to_string(kPayload+8192)+" B; SD: "+
      std::to_string(kPayload)+" B free; Flash: "+std::to_string(kPayload)+" B free; update on Flash";
  run(Dest::DeviceDefault,Reply::Good,noSpace.c_str(),false);
  printf("PASS %s; existing Flash file unchanged\n", noSpace.c_str());
  internal.free=2ull*kPayload+8192; sd.free=kPayload+8192;
  checkPlaceholder(internal);
  run(Dest::SD,Reply::Good,"installed on other storage",false);
  assert(internal.remove(kPath));
  placeholder(sd);
  run(Dest::SD,Reply::CardRemoved,"could not create the download file",false);
  sd.online=true;
  assert(!sd.exists(network::kGameStage));
  checkPlaceholder(sd);
  const std::string total=std::to_string(kPayload);
  run(Dest::SD,Reply::Truncated,("download: -5, 4096 of "+total).c_str(),true);
  run(Dest::SD,Reply::Excess,("download: -6, "+total+" of "+total).c_str(),true);
  run(Dest::SD,Reply::Corrupted,"the download does not match the catalog (SHA-512)",true);
  run(Dest::SD,Reply::Untrusted,"signature does not match (damaged or modified)",true);
  run(Dest::SD,Reply::BadResource,"bad header",true);
  checkPlaceholder(sd);
  run(Dest::SD,Reply::RenameError,"could not publish the game",true);
  checkPlaceholder(sd);
  assert(volumes::setGamePolicy(volumes::GamePolicy::Internal));
  reply=Reply::Good; gets=0; checkPriority=true;
  network::g_radio=true; network::g_st.wifi=network::Wifi::Connected;
  network::g_initial_sync=network::InitialSync::Done; network::g_time_requested=true;
  network::step(); // status in flight, user posts Install before it can return
  assert(interrupted && network::g_want_game=="big");
  network::step(); // actual worker dequeues and installs from the signed Store
  assert(gets==1 && network::status().job==network::Job::Installed && network::status().job_progress==100);
  // Same foreground request while an automatic (read-only) update check has
  // already started: defer and preserve prior state, never mark OTA failed.
  interrupted=false; checkAuto=true; gets=0;
  network::g_initial_sync=network::InitialSync::Update;
  network::step();
  assert(interrupted && network::g_initial_sync==network::InitialSync::Update);
  assert(network::status().update==network::Update::Idle);
  network::step(); assert(gets==1 && network::status().job==network::Job::Installed);
  checkAuto=false; checkPriority=false;
  puts("PASS automatic OTA check yields mid-request, Store publishes first; auto check remains pending");
  puts("PASS blocked Arclet API yields; queued Store Install reaches verified SD publish via real worker");

  assert(!internal.exists(kPath) && fs::file_size(sd.file(kPath))==kPayload);

  dependencyScenario=true; reply=Reply::Good; gets=0;
  internal.mkdir("/apps"); sd.mkdir("/apps");
  sd.free=16000000+volumes::kWriteReserve; internal.free=65536+volumes::kWriteReserve;
  network::doStore(0,0);
  assert(network::status().catalog && network::status().catalog->find("renderer"));
  network::storeInstall("game3d");
  network::step();
  if (network::status().job!=network::Job::Installed) fprintf(stderr, "3d: %s\n", network::status().job_error.c_str());
  assert(network::status().job==network::Job::Installed && gets==2);
  assert(fs::file_size(sd.file("/apps/renderer.arc"))==16000000);
  assert(fs::file_size(internal.file("/games/game3d.arc"))==65536);
  assert(!internal.exists("/apps/renderer.arc") && !sd.exists("/games/game3d.arc"));
  puts("PASS signed required 3D driver (16000000 B) on SD; second capacity check places game on Flash");
  dependencyScenario=false;
  // The actual file loader seeks over the large package and only allocates
  // executable text and mutable data. Read both edges of the file-backed assets.
  auto *file=sd.openRead(kPath);
  loader::Module m;
  assert(file && loader::loadNativeFile(file,kPayload,caps::console(),m)==loader::Error::None);
  assert(m.info.segment.text_size==8 && m.info.flash.resource_size>kPayload-4096);
  char bytes[8]{};
  const auto end=m.info.flash.resource_size;
  assert(loader::readResource(m,0,bytes,4)==4 && memcmp(bytes,"head",4)==0);
  assert(loader::readResource(m,end-4,bytes,8)==4 && memcmp(bytes,"tail",4)==0);
  assert(loader::readResource(m,end,bytes,8)==0);
  loader::unload(m);
  fclose(file);
#if defined(__linux__)
  // getrusage.ru_maxrss can include the pre-exec signer process; VmHWM is
  // reset on exec and measures only the isolated firmware harness.
  std::ifstream proc("/proc/self/status");
  std::string line;
  while (std::getline(proc,line)) {
    if (argc==2 && line.rfind("VmHWM:",0)==0) { printf("host installer/loader %s (32 MiB address-space cap)\n",line.c_str()); break; }
  }
#endif
  printf("PASS signed native Store: exact %u bytes, signed single v1, no downgrade, automatic SD/Flash, bounded assets, boundary/preflight/cleanup/upgrade\n",kPayload);
}
