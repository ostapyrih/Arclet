// Host test for the .arc loader: signature, publisher certificates, segment choice.
// Built by run_loader.py with a generated arc_keys.h; HAL memory is plain malloc here.
#include <stdio.h>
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

// usage: loader_test <file.arc> <expected error number> ...
int main(int argc, char **argv) {
  using namespace arclet;
  int fails = 0;
  for (int i = 1; i + 1 < argc; i += 2) {
    FILE *f = fopen(argv[i], "rb");
    std::vector<uint8_t> b(1 << 16);
    b.resize(fread(b.data(), 1, b.size(), f));
    fclose(f);
    loader::Module m;
    const loader::Error e = loader::load(b.data(), b.size(), m, ARC_MODE_MONO);
    const bool ok = int(e) == atoi(argv[i + 1]);
    const char *name = strrchr(argv[i], '/') ? strrchr(argv[i], '/') + 1 : argv[i];
    printf("%s %s: %s%s%s\n", ok ? "ok  " : "FAIL", name, loader::errorName(e), m.info.signer ? ", signer " : "",
           m.info.signer ? m.info.signer : "");
    fails += !ok;
    loader::unload(m);
  }
  return fails ? 1 : 0;
}
