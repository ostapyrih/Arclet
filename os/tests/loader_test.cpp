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
Arch arch() { return kArchXtensaEsp32; }
void *allocExec(size_t n) { return malloc(n); }
void writeExec(void *d, const void *s, size_t n) { memcpy(d, s, n); }
uint32_t readExecWord(const void *at) { return *static_cast<const uint32_t *>(at); }
void freeExec(void *p) { free(p); }
void *allocData(size_t n) { return malloc(n); }
void freeMem(void *p) { free(p); }
MemInfo memInfo() { return MemInfo{200000, 200000, 100000, 0}; }
}  // namespace arclet::hal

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
    loader::unload(streamed);
    rewind(f);
    std::vector<uint8_t> b(static_cast<size_t>(size));
    if (fread(b.data(), 1, b.size(), f) != b.size()) return 1;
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
