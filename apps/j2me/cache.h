// The converted game in the spare system slot (DESIGN.md, "Where converted games live"):
// this header at offset 0, the linked image (vm/program.h) at kCacheImageOffset, so the
// console can map the image straight from flash. Written by `arclet j2me` for now; the
// console's own installer will write the same thing.
#pragma once
#include <stdint.h>

namespace arclet::j2me {

constexpr uint32_t kCacheMagic = 0x4C534A41;  // "AJSL"
constexpr uint32_t kCacheVersion = 1;
constexpr uint32_t kCacheImageOffset = 0x10000;  // a flash mapping page

struct CacheHeader {
  uint32_t magic, version;
  uint32_t image_size, image_crc;  // crc32 (vm/inflate.h) of the image
  char name[32];     // MIDlet-Name, UTF-8, NUL-terminated
  char vendor[32];   // MIDlet-Vendor
  char version_str[16];
  uint32_t reserved[4];
};

}  // namespace arclet::j2me
