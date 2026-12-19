// The firmware's admission rule over the SDK fixture packages (run_admission.py).
#include <stdio.h>
#include <string.h>

#include <string>

#include "os/kernel/loader/fit.h"

using namespace arclet::loader;

namespace {
struct Profile {
  const char *name;
  struct Entry { uint16_t id, version; } interfaces[20];
  uint8_t arch;
  uint32_t os;
  uint16_t abi_major, abi_minor;
  uint8_t panel;
  uint16_t width, height;
  uint8_t formats;
  uint16_t buttons;
  uint8_t axes;
  bool pointer;
  uint32_t hardware;
};
const Profile kProfiles[] = {
#include "consoles.inc"
};
const Profile *current = nullptr;
uint16_t lookup(uint16_t id) {
  for (const auto &e : current->interfaces)
    if (e.id == id) return e.version;
  return 0;
}
}  // namespace

int main(int argc, char **argv) {
  for (int i = 1; i < argc; ++i) {
    FILE *f = fopen(argv[i], "rb");
    if (!f) return 2;
    fseek(f, 0, SEEK_END);
    const size_t size = size_t(ftell(f));
    std::string name = strrchr(argv[i], '/') + 1;
    name.resize(name.size() - 4);
    for (const Profile &p : kProfiles) {
      current = &p;
      Console c;
      c.arch = p.arch;
      c.os = p.os;
      c.abi_major = p.abi_major;
      c.abi_minor = p.abi_minor;
      c.interface = lookup;
      c.panel = p.panel;
      c.width = p.width;
      c.height = p.height;
      c.formats = p.formats;
      c.buttons = p.buttons;
      c.axes = p.axes;
      c.pointer = p.pointer;
      c.hardware = p.hardware;
      ArcHeader h{};
      ArcManifest m{};
      auto read = [&](size_t offset, void *out, size_t len) {
        return fseek(f, long(offset), SEEK_SET) == 0 && fread(out, 1, len, f) == len;
      };
      const Fit fitted = read(0, &h, sizeof h) ? fitPackage(h, size, c, read, m) : Fit{{}, Misfit::Truncated, 0};
      printf("%s %s %d\n", name.c_str(), p.name, int(fitted.misfit));
    }
    fclose(f);
  }
  return 0;
}
