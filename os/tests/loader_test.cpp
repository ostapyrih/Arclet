// Host test for the .arc loader: signature, publisher certificates, segment choice.
// Built by run_loader.py with a generated arc_keys.h; HAL memory is plain malloc here.
#include <stdio.h>
#include <cassert>
#include "kernel/loader/sha512.h"
#include <stdlib.h>
#include <string.h>

#include <vector>
#include <string>
#include "test_permits.h"

#include "hal/hal.h"
#include "kernel/loader/loader.h"

namespace arclet::hal {
MemInfo testMemory{200000, 200000, 100000, 0};
Arch arch() {
  const char *target = getenv("ARCLET_LOADER_TEST_ARCH");
  return target && !strcmp(target, "esp32s3") ? kArchXtensaEsp32s3 : kArchXtensaEsp32;
}
void *allocExec(size_t n) { return malloc(n); }
void writeExec(void *d, const void *s, size_t n) { memcpy(d, s, n); }
uint32_t readExecWord(const void *at) { return *static_cast<const uint32_t *>(at); }
void freeExec(void *p) { free(p); }
void *allocData(size_t n) { return n <= testMemory.data_largest ? malloc(n) : nullptr; }
void freeMem(void *p) { free(p); }
MemInfo memInfo() { return testMemory; }
}  // namespace arclet::hal

// The console the packages are admitted against: this chip, this OS, every interface
// at 1.0, a mono 128x64 panel with all buttons.
static uint16_t allInterfaces(uint16_t id) { return (id >= 1 && id <= 16) || id == 64 ? ARC_VERSION(1, id == ARC_IF_AUDIO ? 2 : id == ARC_IF_ONLINE) : 0; }
static arclet::loader::Console console() {
  arclet::loader::Console c;
  c.arch = uint8_t(arclet::hal::arch());
  c.os = arclet::loader::systemVersion();
  c.interface = allInterfaces;
  c.panel = ARC_PANEL_MONO;
  c.width = 128;
  c.height = 64;
  c.formats = 1u << ARC_CANVAS_INDEX4 | 1u << ARC_CANVAS_INDEX8;
  c.buttons = 0xFFFF;
  return c;
}
#define ARC_MODE_MONO console()

static void checkResource(const arclet::loader::Module &m) {
  using arclet::loader::readResource;
  const auto size = m.info.flash.resource_size;
  assert(m.data_size == 4 && m.bss_size == 4);
  assert(arclet::hal::readExecWord(m.text + 1) == uint32_t(uintptr_t(m.data)));
  uint32_t data[2];
  memcpy(data, m.data, sizeof data);
  assert(data[0] == 0xAABBCCDD && data[1] == 0);
  char buf[4];
  assert(readResource(m, 0, buf, sizeof buf) == 4 && !memcmp(buf, "map!", 4));
  assert(readResource(m, size - 3, buf, sizeof buf) == 3 && !memcmp(buf, "end", 3));
  assert(readResource(m, size, buf, sizeof buf) == 0 && readResource(m, 0, nullptr, 1) == -1);
}

// usage: loader_test <file.arc> <expected error number>[s|n] ...  (s/n: may / may not be a system app)
int main(int argc, char **argv) {
  using namespace arclet;
  int fails = 0;
  for (int i = 1; i + 1 < argc; i += 2) {
    FILE *f = fopen(argv[i], "rb");
    if (!f || fseek(f, 0, SEEK_END) != 0) return 1;
    const long size = ftell(f);
    if (size < 0 || fseek(f, 0, SEEK_SET) != 0) return 1;
    loader::Info staged;
    const auto staged_error = loader::verifyInstall(f, size_t(size), ARC_MODE_MONO, staged);
    const std::string fixture = argv[i];
    // Developer mode: any key or none, but never a system app, and a known key must still match.
    const std::pair<const char *, loader::Error> kept[] = {
        {"/unsigned.arc", loader::Error::None}, {"/dev_key_in_release.arc", loader::Error::None},
        {"/unsigned_system_usb.arc", loader::Error::UntrustedKey}, {"/local_signed_system_usb.arc", loader::Error::UntrustedKey},
        {"/bit_flipped.arc", loader::Error::BadSignature}};
    for (const auto &[name, wanted] : kept) {
      if (fixture.find(name) == std::string::npos) continue;
      loader::Info info;
      assert(loader::verifyInstall(f, size_t(size), ARC_MODE_MONO, info, loader::InstallSource::Developer) == wanted);
    }
    if (fixture.find("/dev_key_in_release.arc") != std::string::npos ||
        fixture.find("/local_signed_system_usb.arc") != std::string::npos ||
        fixture.find("/local_signed_tampered.arc") != std::string::npos) {
      loader::Info local;
      const auto keyed = loader::verifyInstall(f, size_t(size), ARC_MODE_MONO, local,
                                                loader::InstallSource::LocalUsbGame, usbFixtureKey);
      using loader::Error;
      assert(staged_error == Error::UntrustedKey);
      if (fixture.find("/dev_key_in_release.arc") != std::string::npos) {
        assert(keyed == Error::None && !strcmp(local.signer, "dev"));
        assert(loader::verifyInstall(f, size_t(size), ARC_MODE_MONO, local,
                                    loader::InstallSource::Normal, usbFixtureKey) == Error::UntrustedKey);
      } else {
        assert(keyed == (fixture.find("/local_signed_tampered.arc") != std::string::npos ?
                         Error::BadSignature : Error::UntrustedKey));
      }
    }
    if (fixture.find("/unsigned.arc") != std::string::npos ||
        fixture.find("/unsigned_system_usb.arc") != std::string::npos ||
        fixture.find("/app_permissions.arc") != std::string::npos ||
        fixture.find("/dev_key_in_release.arc") != std::string::npos ||
        fixture.find("/bit_flipped.arc") != std::string::npos) {
      loader::Info local;
      const auto usb = loader::verifyInstall(f, size_t(size), ARC_MODE_MONO, local,
                                             loader::InstallSource::LocalUsbGame);
      if (fixture.find("/unsigned.arc") != std::string::npos) {
        assert(staged_error == loader::Error::Unsigned && usb == loader::Error::None);
        assert(local.manifest.kind == ARC_KIND_GAME && !local.signer && !loader::systemTrusted(local));
      } else if (fixture.find("/dev_key_in_release.arc") != std::string::npos ||
                 fixture.find("/bit_flipped.arc") != std::string::npos) {
        assert(staged_error == usb && usb != loader::Error::None);
      } else {
        assert(usb == loader::Error::UntrustedKey);
      }
    }
    loader::Module streamed;
    const auto file_error = loader::loadFile(f, size_t(size), streamed, ARC_MODE_MONO);
    if (file_error == loader::Error::None && staged.flash.resource_size) {
      assert(streamed.resource_file == f && !streamed.resource_bytes);
      checkResource(streamed);
    }
    loader::unload(streamed);
    rewind(f);
    std::vector<uint8_t> b(static_cast<size_t>(size));
    if (fread(b.data(), 1, b.size(), f) != b.size()) return 1;
    if (file_error == loader::Error::None && staged.flash.resource_size) {
      const auto normal = hal::testMemory;
      hal::testMemory.data_largest = 8;  // the module needs a single 12-byte allocation
      loader::Module limited;
      assert(loader::loadFile(f, size_t(size), limited, ARC_MODE_MONO) == loader::Error::NoDataBlock);
      assert(!limited.text && !limited.data);
      assert(loader::load(b.data(), b.size(), limited, ARC_MODE_MONO) == loader::Error::NoDataBlock);
      hal::testMemory.data_free = 8;
      assert(loader::loadFile(f, size_t(size), limited, ARC_MODE_MONO) == loader::Error::NoDataMemory);
      assert(!limited.text && !limited.data);
      assert(loader::load(b.data(), b.size(), limited, ARC_MODE_MONO) == loader::Error::NoDataMemory);
      hal::testMemory = normal;
      puts("ok   distinguish fragmented DRAM from insufficient total DRAM");
    }
    if (strstr(argv[i],"/unsigned.arc")) {
      Sha512 hash;
      hash.init();
      hash.update(b.data(),b.size());
      uint8_t bytes[64];
      hash.final(bytes);
      char pin[129];
      for (int j=0;j<64;j++) snprintf(pin+2*j,3,"%02x",bytes[j]);
      loader::Module trial;
      using loader::Error;
      loader::TestGrant grant;
      constexpr uint64_t issued = 1797415200, end = issued + 28*86400, request = 9000000;
      constexpr uint64_t now = request + 500000, stop = request + (28*86400ULL - 1)*1000000 - 600000;
      auto authorize = [&](std::string_view permit, uint64_t server = 1797415200,
                           int64_t utc = 1797415200) {
        return grant.authorize("test", pin, permit, server, request, now, utc);
      };
      auto load = [&](uint64_t t, int64_t utc) {
        return loader::loadTest(f,grant,trial,ARC_MODE_MONO,t,utc);
      };
      assert(load(now,issued)==Error::TestExpired);
#ifndef ARCLET_TEST_SIGNER_HEX
      assert(authorize(validPermit)==Error::UntrustedKey);
      puts("ok   unconfigured firmware refuses private tests");
#else
      assert(authorize(validPermit)==Error::None);
      assert(load(now,issued)==Error::None);
      assert(trial.privateTest && !trial.info.signer && !trial.info.manifest.permissions);
      assert(!trial.databaseGame[0]);  // ordinary signed test does not enable Database
      assert(std::string(trial.name)=="test_"+std::string(pin,20));
      assert(!trial.testExpired(stop-1) && trial.testExpired(stop));
      loader::unload(trial);
      assert(!trial.testExpired(stop));
      assert(load(now,end)==Error::TestExpired);
      assert(load(now,0)==Error::TestExpired);
      assert(load(request-1,issued)==Error::TestExpired);
      assert(load(stop,issued)==Error::TestExpired);  // rolled-back clock, dialog left open
      assert(load(stop-1,end-2)==Error::None);
      loader::unload(trial);
      assert(authorize(validPermit,0)==Error::TestExpired);
      assert(authorize(validPermit,issued-1)==Error::TestExpired);
      assert(authorize(validPermit,end)==Error::TestExpired);
      assert(authorize(validPermit,end-1)==Error::TestExpired); // final uncertain second
      assert(authorize(validPermit,issued,0)==Error::TestExpired);
      assert(authorize(validPermit,issued,end)==Error::TestExpired);
      for (auto permit : {overlong, emptyRange, reverseRange})
        assert(authorize(permit)==Error::TestExpired);
      for (auto permit : {wrongData, wrongMagic, wrongPadding, storeSigner, otherGame, "", "00"})
        assert(authorize(permit)==Error::BadSignature);
      auto changed = std::string(validPermit);
      changed.back() ^= 1;
      assert(authorize(changed)==Error::BadSignature);
      assert(load(now,issued)==Error::TestExpired); // no reuse after failed authorization
      assert(grant.authorize("other",pin,otherGame,issued,request,now,issued)==Error::None);
      assert(load(now,issued)==Error::BadHeader); // permit slug disagrees with manifest
      assert(authorize(validPermit)==Error::None);
      FILE *tampered=tmpfile();
      assert(tampered && fwrite(b.data(),1,b.size()-1,tampered)==b.size()-1);
      assert(loader::loadTest(tampered,grant,trial,ARC_MODE_MONO,now,issued)==Error::BadSignature);
      fclose(tampered);
      pin[0]^=1;
      assert(authorize(validPermit)==Error::BadSignature);
      puts("ok   AT28 signature, 28-day ceiling, package binding, expiry and clock rollback");
#endif
    }
#ifdef ARCLET_TEST_SIGNER_HEX
    if (strstr(argv[i],"/testers_newer_os.arc")) {
      Sha512 hash;
      hash.init();
      hash.update(b.data(), b.size());
      uint8_t bytes[64];
      hash.final(bytes);
      char pin[129];
      for (int j=0; j<64; ++j) snprintf(pin+2*j, 3, "%02x", bytes[j]);
      loader::Module trial;
      loader::TestGrant grant;
      constexpr uint64_t issued = 1797415200, requested = 9000000, now = 9500000;
      assert(grant.authorize("test", pin, newerOSPermit, issued, requested, now, issued)==loader::Error::None);
      const auto notReached = +[](const loader::Module &) { assert(false && "incompatible tester issued a launch scope"); };
      assert(loader::loadTest(f, grant, trial, ARC_MODE_MONO, now, issued, notReached)==loader::Error::NeedsSystem);
      assert(!trial.serviceLaunch.active());
      puts("ok   signed AT28 package obeys ACMP minimum before exposing a service launch");
    }
    if (strstr(argv[i],"/testers_database.arc")) {
      Sha512 hash;
      hash.init();
      hash.update(b.data(),b.size());
      uint8_t bytes[64];
      hash.final(bytes);
      char pin[129];
      for (int j=0;j<64;j++) snprintf(pin+2*j,3,"%02x",bytes[j]);
      loader::Module trial;
      loader::TestGrant grant;
      constexpr uint64_t issued = 1797415200, requested = 9000000, now = 9500000;
      assert(grant.authorize("test",pin,validPermit,issued,requested,now,issued)==loader::Error::BadSignature);
      assert(grant.authorize("test",pin,databasePermit,issued,requested,now,issued)==loader::Error::None);
      assert(loader::loadTest(f,grant,trial,ARC_MODE_MONO,now,issued)==loader::Error::None);
      assert(trial.privateTest && !trial.info.manifest.permissions);
      assert(std::string(trial.name)=="test_"+std::string(pin,20));
      assert(trial.serviceLaunch.origin==loader::GameServiceLaunch::Origin::Testers && trial.serviceLaunch.active());
      assert(!strcmp(trial.serviceLaunch.game,"test") && !memcmp(trial.serviceLaunch.digest,bytes,sizeof bytes));
      assert(!strcmp(trial.databaseGame,"test") && !memcmp(trial.databaseDigest,bytes,sizeof bytes));
      loader::unload(trial);
      puts("ok   signed Database Testers proof retains exact original game/hash, not generic Wi-Fi/sessions or a public save ID");
    }
#endif
    if(fixture.find("/service_lane_")!=std::string::npos) {
      const bool usb=fixture.find("/service_lane_usb.arc")!=std::string::npos;
      loader::Module verified;
      const auto source=usb?loader::InstallSource::LocalUsbGame:loader::InstallSource::Normal;
      assert(loader::verifyInstall(f,size,ARC_MODE_MONO,verified.info,source,usb ? usbFixtureKey : nullptr)==loader::Error::None);
      if(usb) assert(!loader::rememberInstalledGameServices(f,size,verified,false));
      assert(loader::rememberInstalledGameServices(f,size,verified,usb));
      const auto &proof=verified.serviceLaunch;
      using Origin=loader::GameServiceLaunch::Origin;
      assert(proof.active() && proof.origin==(usb?Origin::Development:Origin::Store));
      Sha512 hash;hash.init();hash.update(b.data(),b.size());uint8_t digest[64];hash.final(digest);
      assert(!strcmp(proof.game,"test") && !memcmp(proof.digest,digest,sizeof digest));
      loader::unload(verified);assert(!verified.serviceLaunch.active());
    }
    fclose(f);
    loader::Module m;
    const loader::Error e = loader::load(b.data(), b.size(), m, ARC_MODE_MONO);
    if (e == loader::Error::None && staged.flash.resource_size) {
      assert(m.resource_bytes && !m.resource_file);
      checkResource(m);
    }
    const char last = argv[i + 1][strlen(argv[i + 1]) - 1];
    const bool sys_ok = last == 's' ? loader::systemTrusted(m.info) : last == 'n' ? !loader::systemTrusted(m.info) : true;
    const char *wanted = strchr(argv[i + 1], 'p');  // "0p5": accepted with these permissions
    const bool may = !wanted || m.info.permissions == strtoul(wanted + 1, nullptr, 0);
    const bool ok = int(e) == atoi(argv[i + 1]) && staged_error == e && file_error == e && sys_ok && may;
    const char *name = strrchr(argv[i], '/') ? strrchr(argv[i], '/') + 1 : argv[i];
    printf("%s %s: %s%s%s%s\n", ok ? "ok  " : "FAIL", name, loader::errorName(e), m.info.signer ? ", signer " : "",
           m.info.signer ? m.info.signer : "", last == 's' ? ", may be a system app" : last == 'n' ? ", not a system app" : "");
    fails += !ok;
    loader::unload(m);
  }
  return fails ? 1 : 0;
}
