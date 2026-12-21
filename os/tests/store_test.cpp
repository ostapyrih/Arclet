// Host test for the store catalog: signature (root key or certified store key),
// format, per-game checks, compatibility, and that the hash matches the module.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <set>
#include <string>
#include <vector>

#include "hal/hal.h"
#include "kernel/loader/sha512.h"
#include "kernel/store/catalog.h"

#include <arclet/system_api.h>

namespace arclet::hal {  // the loader links against these; the catalog check never calls them
Arch arch() { return kArchXtensaEsp32; }
void *allocExec(size_t n) { return malloc(n); }
void writeExec(void *d, const void *s, size_t n) { memcpy(d, s, n); }
uint32_t readExecWord(const void *at) { return *static_cast<const uint32_t *>(at); }
void freeExec(void *p) { free(p); }
void *allocData(size_t n) { return malloc(n); }
void freeMem(void *p) { free(p); }
MemInfo memInfo() { return MemInfo{200000, 200000, 100000, 0}; }
}  // namespace arclet::hal

using namespace arclet;
static int fails = 0;

static void expect(bool ok, const char *what) {
  printf("%s %s\n", ok ? "ok  " : "FAIL", what);
  fails += !ok;
}

static std::vector<uint8_t> readFile(const char *path) {
  std::vector<uint8_t> b;
  FILE *f = fopen(path, "rb");
  if (!f) return b;
  uint8_t buf[4096];
  for (size_t n; (n = fread(buf, 1, sizeof buf, f)) > 0;) b.insert(b.end(), buf, buf + n);
  fclose(f);
  return b;
}

static void hostTests() {
  using store::urlAllowed;
  const char *h = "ostapyrih.github.io,api.example.org";
  expect(urlAllowed("https://ostapyrih.github.io/Arclet-Store/motd.txt", h, false) &&
             urlAllowed("https://API.example.org:443/x?y", h, false),
         "online: listed hosts over https");
  expect(!urlAllowed("http://ostapyrih.github.io/x", h, false) && urlAllowed("http://ostapyrih.github.io/x", h, true),
         "online: http only in developer builds");
  expect(!urlAllowed("https://evil.org/x", h, false) && !urlAllowed("https://github.io/x", h, false) &&
             !urlAllowed("https://ostapyrih.github.io.evil.org/", h, false) &&
             !urlAllowed("https://ostapyrih.github.io@evil.org/", h, false) && !urlAllowed("ftp://a", h, true) &&
             !urlAllowed("https://", h, false) && !urlAllowed("https://x", "", false),
         "online: other hosts refused");
}

// Verify the exact Store-produced directory with firmware verification code.
int main(int argc, char **argv) {
  if (argc == 3 && !strcmp(argv[1], "--site")) {
    const std::string dir = argv[2];
    auto verify = [&](const std::string &name, auto parse) {
      auto bytes = readFile((dir+"/"+name).c_str());
      auto sig = readFile((dir+"/"+name+".sig").c_str());
      auto result = parse(std::string(bytes.begin(), bytes.end()), sig);
      if (result != store::Check::Ok) fprintf(stderr, "%s: %s\n", name.c_str(), store::checkName(result));
      return result == store::Check::Ok;
    };
    store::Index idx;
    if (!verify("index.json",[&](const auto &t,const auto &s){return store::parseIndex(t,s,idx);})) return 1;
    for (const uint8_t arch : {ARC_ARCH_XTENSA_ESP32, ARC_ARCH_XTENSA_ESP32S3}) {
      std::set<std::string> ids;
      store::Catalog system;
      if (!verify(idx.revision+"/system.json",[&](const auto &t,const auto &s){return store::parseSystem(t,s,idx,system,arch);})) return 1;
      for (uint32_t n=1;n<=idx.pages;++n) {
        store::Catalog page;
        if (!verify(idx.revision+"/pages/"+std::to_string(n)+".json",[&](const auto &t,const auto &s){return store::parsePage(t,s,idx,n,page,arch);})) return 1;
        for (const auto &g : page.games) {
          store::Entry d;
          if (!ids.insert(g.id).second || !verify(idx.revision+"/games/"+g.id+".json",
              [&](const auto &t,const auto &s){return store::parseDetail(t,s,idx,g.id,d,arch);}) ||
              d.version_text!=g.version_text) return 1;
        }
      }
      if (ids.size()!=idx.total) return 1;
      printf("verified v1 revision %s, arch %u, %zu games, %zu system entries\n",
             idx.revision.c_str(), arch, ids.size(), system.games.size());
    }
    return 0;
  }
  if (argc > 2 && !strcmp(argv[1], "--auth") && (argc % 2)==0) {
    for (int i=2;i+1<argc;i+=2) {
      store::Index idx;
      const auto bytes=readFile(argv[i]);
      const auto sig=readFile((std::string(argv[i])+".sig").c_str());
      expect(int(store::parseIndex(std::string(bytes.begin(),bytes.end()),sig,idx))==atoi(argv[i+1]), argv[i]);
    }
    return fails ? 1 : 0;
  }
  if (argc == 3 && !strcmp(argv[1], "--v1")) {
    const std::string dir = argv[2];
    auto read = [&](const char *name) {
      auto data = readFile((dir + "/" + name + ".json").c_str());
      return std::string(data.begin(), data.end());
    };
    auto sig = [&](const char *name) { return readFile((dir + "/" + name + ".json.sig").c_str()); };
    store::Index index;
    store::Catalog page, system;
    store::Entry detail;
    using store::Check;
    constexpr uint8_t arch = ARC_ARCH_XTENSA_ESP32;
    expect(store::parseIndex(read("index"), sig("index"), index) == Check::Ok && index.total == 3 && index.pages == 1,
           "v1 signed index");
    expect(store::parseIndex(read("index") + " ", sig("index"), index) == Check::BadSignature,
           "v1 tampered index rejected");
    expect(store::parsePage(read("page"), sig("page"), index, 1, page, arch) == Check::Ok &&
           page.games.size() == 3 && page.games[0].id == "bounce" && page.games[0].url.empty(), "v1 summary without package fields");
    expect(store::parsePage(read("page"), sig("page"), index, 2, page, arch) == Check::BadCatalog,
           "v1 wrong page rejected");
    expect(store::parsePage(read("wrong"), sig("wrong"), index, 1, page, arch) == Check::BadCatalog,
           "v1 signed page from another revision rejected");
    expect(store::parsePage(read("oversized"), sig("oversized"), index, 1, page, arch) == Check::BadCatalog,
           "v1 page size bounded even when signed");
    expect(store::parseSystem(read("system"), sig("system"), index, system, arch) == Check::Ok &&
           system.find("store") && system.find("store")->system, "v1 separate signed system updates");
    expect(system.find("soft3d") && system.find("soft3d")->driver && !system.find("soft3d")->system &&
           !system.find("store")->driver, "v1 drivers come with the system list");
    if (const store::Entry *d = system.find("soft3d"))
      expect(d->facts.provides == ARC_DRIVER_RENDER3D && d->facts.version == 1 && d->facts.priority == 0 &&
                 d->facts.hardware == ARC_HW_COLOR_DISPLAY,
             "v1 a driver's catalog record says what it provides and needs");
    {  // one rule for every console: provides, interface version, hardware, then priority and version
      constexpr uint32_t kGpu = 1u << 16;
      store::Catalog c;
      auto add = [&](const char *id, uint8_t provides, uint8_t version, uint16_t priority, uint32_t hw,
                     uint32_t game_version, uint32_t archs = 1u << ARC_ARCH_XTENSA_ESP32) {
        store::Entry e;
        e.id = id;
        e.driver = true;
        e.archs = archs;
        e.abi_major = ARC_ABI_MAJOR;
        e.abi_minor = ARC_ABI_MINOR;
        e.version = game_version;
        e.facts = {provides, version, priority, hw, game_version};
        c.games.push_back(e);
      };
      add("soft3d", ARC_DRIVER_RENDER3D, 1, 0, ARC_HW_COLOR_DISPLAY, 0x000100);
      add("soft3d-next", ARC_DRIVER_RENDER3D, 1, 0, ARC_HW_COLOR_DISPLAY, 0x000200);
      add("gpu3d", ARC_DRIVER_RENDER3D, 1, 10, ARC_HW_COLOR_DISPLAY | kGpu, 0x000100);
      add("gpu3d-s3", ARC_DRIVER_RENDER3D, 1, 20, ARC_HW_COLOR_DISPLAY | kGpu, 0x000100, 1u << ARC_ARCH_XTENSA_ESP32S3);
      add("r3d-v2", ARC_DRIVER_RENDER3D, 2, 30, ARC_HW_COLOR_DISPLAY, 0x000100);
      const uint32_t os = 0x00FFFF;
      auto pick = [&](uint32_t hw) {
        const store::Entry *e = store::pickDriver(c, ARC_DRIVER_RENDER3D, 1, hw, ARC_ARCH_XTENSA_ESP32, os);
        return e ? e->id : std::string("-");
      };
      expect(pick(ARC_HW_COLOR_DISPLAY) == "soft3d-next", "drivers: the newest portable driver without an accelerator");
      expect(pick(ARC_HW_COLOR_DISPLAY | kGpu) == "gpu3d", "drivers: the accelerator's driver where the board has it");
      expect(pick(ARC_HW_MONO_DISPLAY | kGpu) == "-", "drivers: none when the hardware a driver needs is missing");
      expect(!store::pickDriver(c, 2, 1, ~0u, ARC_ARCH_XTENSA_ESP32, os), "drivers: none for another interface");
      expect(store::pickDriver(c, ARC_DRIVER_RENDER3D, 1, ARC_HW_COLOR_DISPLAY | kGpu, ARC_ARCH_XTENSA_ESP32S3, os)->id ==
                 "gpu3d-s3", "drivers: the chip's own code decides among the rest");
    }
    store::Catalog drivers;
    expect(store::parsePage(read("driverpage"), sig("driverpage"), index, 1, drivers, arch) == Check::BadCatalog,
           "v1 a games page cannot carry a driver");
    expect(store::parseDetail(read("detail"), sig("detail"), index, "bounce", detail, arch) == Check::Ok &&
           detail.url.find("https://example.org/") == 0, "v1 verified install by ID");
    expect(store::parseDetail(read("detail"), sig("detail"), index, "wrong", detail, arch) == Check::BadCatalog,
           "v1 rejects another ID's signed install details");
    store::Entry other;
    expect(store::parseDetail(read("otherchip"), sig("otherchip"), index, "s3only", other, arch) == Check::Ok &&
           other.url.empty() && !other.size && !strcmp(store::systemMisfit(other, arch, 0x000200), "arch"),
           "v1 a game for another chip opens but has no package here");
    expect(store::parseDetail(read("otherchip"), sig("otherchip"), index, "s3only", other, ARC_ARCH_XTENSA_ESP32S3) == Check::Ok &&
           other.url == "https://example.org/store/games/s3only-0.1.0.esp32s3.arc", "v1 the other chip gets its own package");
    expect(store::parseDetail(read("untargeted"), sig("untargeted"), index, "bounce", other, arch) == Check::BadCatalog ||
           (!other.archs && other.url.empty()), "v1 a record without targets is refused");
    hostTests();
    const store::Entry *b = &detail, *s3 = page.find("s3only"), *fut = page.find("future");
    const store::Entry *app = system.find("store");
    expect(app && app->system && b && !b->system, "catalog: \"kind\": \"system\" marks the Store app, not the games");
    expect(app && app->url == "https://example.org/store/games/store-0.1.0.esp32.arc",
           "catalog: a per-chip download uses this ESP32's signed package");
    const std::vector<uint8_t> arc = readFile((dir + "/good/games/bounce-0.1.0.esp32.arc").c_str());
    Sha512 h;
    uint8_t d[64];
    h.init();
    h.update(arc.data(), arc.size());
    h.final(d);
    expect(b && b->size == arc.size() && !memcmp(d, b->sha512, 64), "catalog: hash and size match the module");
    expect(b && b->url == "https://example.org/store/games/bounce-0.1.0.esp32.arc", "catalog: absolute signed download URL");
    expect(b && b->name_uk == "Гра bounce" && b->author == "Tester" && b->manifest.buttons_required == ARC_BTN_UP &&
               b->manifest.panels == ((1u << ARC_PANEL_MONO) | (1u << ARC_PANEL_COLOR)) && b->manifest.ram_min == 9000,
           "catalog: the signed manifest comes with the entry");
    const uint32_t sys = 0x000200;  // 0.2.0
    expect(b && !store::systemMisfit(*b, ARC_ARCH_XTENSA_ESP32, sys), "fit: plays here");
    expect(s3 && !strcmp(store::systemMisfit(*s3, ARC_ARCH_XTENSA_ESP32, sys), "arch") &&
               !store::systemMisfit(*s3, ARC_ARCH_XTENSA_ESP32S3, sys),
           "fit: no code for this chip");
    expect(fut && !strcmp(store::systemMisfit(*fut, ARC_ARCH_XTENSA_ESP32, sys), "system"), "fit: needs a newer system");
    auto otherAbi = *b;
    otherAbi.abi_major = ARC_ABI_MAJOR;
    otherAbi.abi_minor = ARC_ABI_MINOR + 1;
    const char *misfit = store::systemMisfit(otherAbi, ARC_ARCH_XTENSA_ESP32, sys);
    expect(misfit && !strcmp(misfit, "abi"), "fit: a newer ABI minor is not a newer system requirement");
    otherAbi.abi_major = 0;
    otherAbi.abi_minor = 3;
    misfit = store::systemMisfit(otherAbi, ARC_ARCH_XTENSA_ESP32, sys);
    expect(misfit && !strcmp(misfit, "abi"), "fit: a pre-release ABI never runs");
    const ArcManifest &m = store::manifestOf(*b);
    expect(!strcmp(m.id, "bounce"), "fit: manifest for the console check");
    return fails ? 1 : 0;
  }
  return 2;
}
