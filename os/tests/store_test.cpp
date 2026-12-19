#include "kernel/native_abi.h"
// Host test for the store catalog: signature (root key or certified store key),
// format, per-game checks, compatibility, and that the hash matches the module.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

// usage: store_test <name> <catalog.json> <sig> <expected Check> <games> <module of "bounce" or -> ...
int main(int argc, char **argv) {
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
    expect(store::parseIndex(read("index"), sig("index"), index) == Check::Ok && index.total == 1 && index.pages == 1,
           "v1 signed index");
    expect(store::parseIndex(read("index") + " ", sig("index"), index) == Check::BadSignature,
           "v1 tampered index rejected");
    expect(store::parsePage(read("page"), sig("page"), index, 1, page, arch) == Check::Ok &&
           page.games.size() == 1 && page.games[0].id == "bounce" && page.games[0].url.empty(), "v1 summary without package fields");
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
        e.abi_major = ARCLET_ABI_MAJOR;
        e.abi_minor = ARCLET_ABI_MINOR;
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
    return fails ? 1 : 0;
  }
  hostTests();
  for (int i = 1; i + 5 < argc; i += 6) {
    const char *name = argv[i];
    const std::vector<uint8_t> js = readFile(argv[i + 1]), sig = readFile(argv[i + 2]);
    store::Catalog c;
    const store::Check r =
        store::parse(std::string(js.begin(), js.end()), sig, "https://example.org/store/catalog.json", c, ARC_ARCH_XTENSA_ESP32);
    bool ok = int(r) == atoi(argv[i + 3]) && (r != store::Check::Ok || int(c.games.size()) == atoi(argv[i + 4]));
    char what[200];
    snprintf(what, sizeof what, "catalog %s: %s, %u games, signer %s", name, store::checkName(r),
             unsigned(c.games.size()), c.signer.c_str());
    expect(ok, what);
    if (!ok || strcmp(argv[i + 5], "-") == 0) continue;
    // the full check on one good catalog
    const store::Entry *b = c.find("bounce"), *s3 = c.find("s3only"), *fut = c.find("future");
    const store::Entry *app = c.find("store");
    expect(app && app->system && b && !b->system, "catalog: \"kind\": \"system\" marks the Store app, not the games");
    expect(app && app->url == "https://example.org/store/games/store-0.1.0.esp32.arc",
           "catalog: a per-chip download uses this ESP32's signed package");
    const std::vector<uint8_t> arc = readFile(argv[i + 5]);
    Sha512 h;
    uint8_t d[64];
    h.init();
    h.update(arc.data(), arc.size());
    h.final(d);
    expect(b && b->size == arc.size() && !memcmp(d, b->sha512, 64), "catalog: hash and size match the module");
    expect(b && b->url == "https://example.org/store/games/bounce-0.1.0.arc", "catalog: relative game url resolved");
    expect(b && b->name_uk == "Гра bounce" && b->author == "Tester" && b->buttons == ARC_BTN_CORE &&
               b->uses == ARC_FEAT_NET && b->display_modes == (ARC_MODE_MONO | ARC_MODE_COLOR) && b->ram == 9000,
           "catalog: fields read from the module");
    const uint32_t sys = 0x000100;  // 0.1.0
    expect(b && !store::systemMisfit(*b, ARC_ARCH_XTENSA_ESP32, sys), "fit: plays here");
    expect(s3 && !strcmp(store::systemMisfit(*s3, ARC_ARCH_XTENSA_ESP32, sys), "arch") &&
               !store::systemMisfit(*s3, ARC_ARCH_XTENSA_ESP32S3, sys),
           "fit: no code for this chip");
    expect(fut && !strcmp(store::systemMisfit(*fut, ARC_ARCH_XTENSA_ESP32, sys), "system"), "fit: needs a newer system");
    static_assert(arclet::native_abi::accepts(0, 2, 0, 2));
    static_assert(!arclet::native_abi::accepts(0, 1, 0, 2));  // before 1.0 only the same minor runs
    static_assert(!arclet::native_abi::accepts(0, 2, 0, 1));
    static_assert(!arclet::native_abi::accepts(0, 0, 0, 2));
    static_assert(!arclet::native_abi::accepts(1, 0, 0, 2));
    auto otherAbi = *b;
    otherAbi.abi_major = ARCLET_ABI_MAJOR;
    otherAbi.abi_minor = ARCLET_ABI_MINOR + 1;
    const char *misfit = store::systemMisfit(otherAbi, ARC_ARCH_XTENSA_ESP32, sys);
    expect(misfit && !strcmp(misfit, "abi"), "fit: newer native ABI is not a newer system requirement");
    otherAbi.abi_minor = 0;
    misfit = store::systemMisfit(otherAbi, ARC_ARCH_XTENSA_ESP32, sys);
    expect(misfit && !strcmp(misfit, "abi"), "fit: unknown pre-freeze native ABI remains unsupported");
    const ArcManifest m = store::manifestOf(*b);
    expect(m.buttons_required == ARC_BTN_CORE && !strcmp(m.id, "bounce"), "fit: manifest for the caps check");
  }
  return fails ? 1 : 0;
}
