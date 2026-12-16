// Host test for the .arc loader: signature, publisher certificates, segment choice.
// Built by run_loader.py with a generated arc_keys.h; HAL memory is plain malloc here.
#include <stdio.h>
#include <cassert>
#include "kernel/loader/sha512.h"
#include <stdlib.h>
#include <string.h>

#include <vector>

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
      assert(loader::loadTest(f,"test",pin,trial,ARC_MODE_MONO)==loader::Error::None);
      assert(trial.privateTest && !trial.info.signer && !trial.info.manifest.uses);
      loader::unload(trial);
      assert(loader::loadTest(f,"other",pin,trial,ARC_MODE_MONO)==loader::Error::BadHeader);
      pin[0]^=1;
      assert(loader::loadTest(f,"test",pin,trial,ARC_MODE_MONO)==loader::Error::BadSignature);
      puts("ok   private test requires the exact package and game");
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
    const bool ok = int(e) == atoi(argv[i + 1]) && staged_error == e && file_error == e && sys_ok;
    const char *name = strrchr(argv[i], '/') ? strrchr(argv[i], '/') + 1 : argv[i];
    printf("%s %s: %s%s%s%s\n", ok ? "ok  " : "FAIL", name, loader::errorName(e), m.info.signer ? ", signer " : "",
           m.info.signer ? m.info.signer : "", last == 's' ? ", may be a system app" : last == 'n' ? ", not a system app" : "");
    fails += !ok;
    loader::unload(m);
  }
  return fails ? 1 : 0;
}
