// Converts a jar for the console: j2me_convert <library classes dir> <game.jar> <out.bin>
// out.bin is what goes into the spare system slot: the cache header (cache.h), then the
// linked image at kCacheImageOffset.
#include <stdio.h>
#include <string.h>

#include <filesystem>
#include <fstream>
#include <iterator>

#include "cache.h"
#include "tools/convert.h"
#include "vm/inflate.h"
#include "vm/program.h"

using namespace arclet::j2me;

int main(int argc, char **argv) {
  if (argc != 4) {
    fprintf(stderr, "usage: j2me_convert <library classes dir> <game.jar> <out.bin>\n");
    return 2;
  }
  std::vector<ClassFile> lib;
  for (const auto &e : std::filesystem::recursive_directory_iterator(argv[1])) {
    if (e.path().extension() != ".class") continue;
    std::ifstream f(e.path(), std::ios::binary);
    const std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), {});
    ClassFile c;
    std::string err;
    if (!parseClass(b.data(), b.size(), c, &err)) {
      fprintf(stderr, "%s: %s\n", e.path().c_str(), err.c_str());
      return 2;
    }
    lib.push_back(std::move(c));
  }
  std::ifstream f(argv[2], std::ios::binary);
  const std::vector<uint8_t> jar((std::istreambuf_iterator<char>(f)), {});
  std::vector<uint8_t> image;
  JarInfo info;
  std::string err;
  if (!convertJar(lib, jar.data(), jar.size(), image, info, err)) {
    fprintf(stderr, "%s: %s\n", argv[2], err.c_str());
    return 1;
  }
  CacheHeader h{};
  h.magic = kCacheMagic;
  h.version = kCacheVersion;
  h.image_size = uint32_t(image.size());
  h.image_crc = crc32(image.data(), image.size());
  strncpy(h.name, info.name.c_str(), sizeof h.name - 1);
  strncpy(h.vendor, info.vendor.c_str(), sizeof h.vendor - 1);
  strncpy(h.version_str, info.version.c_str(), sizeof h.version_str - 1);
  std::vector<uint8_t> out(kCacheImageOffset, 0xFF);
  memcpy(out.data(), &h, sizeof h);
  out.insert(out.end(), image.begin(), image.end());
  std::ofstream(argv[3], std::ios::binary).write(reinterpret_cast<const char *>(out.data()), std::streamsize(out.size()));
  printf("%s (%s %s): %zu bytes linked with the library\n", info.name.c_str(), info.vendor.c_str(),
         info.version.c_str(), image.size());
  return 0;
}
