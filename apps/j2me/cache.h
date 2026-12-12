// A prepared J2ME image and its streamable installation package.
#pragma once
#include <stdint.h>

namespace arclet::j2me {

constexpr uint32_t kCacheMagic = 0x4C534A41;  // "AJSL"
constexpr uint32_t kCacheVersion = 1;
constexpr uint32_t kInstalledCacheVersion = 2;  // not a legacy USB installation
constexpr uint32_t kCacheImageOffset = 0x10000;  // a flash mapping page
constexpr uint32_t kPackageMagic = 0x4B50324A;  // "J2PK"
constexpr uint32_t kPackageVersion = 1;
constexpr uint32_t kPackageBlock = 8192;

struct CacheHeader {
  uint32_t magic, version;
  uint32_t image_size, image_crc;  // crc32 (vm/inflate.h) of the image
  char name[32];     // MIDlet-Name, UTF-8, NUL-terminated
  char vendor[32];   // MIDlet-Vendor
  char version_str[16];
  uint32_t jar_crc;  // previous save ID, used to carry existing saves forward
  uint32_t has_suite_id;  // 0 in older cache headers
  uint8_t suite_id[8];    // digest of the full MIDlet-Vendor and MIDlet-Name
};

// A .j2p on the games volume: header, then one block per 8 KiB of expanded image.
// Each block starts with a little-endian u32 length, followed by raw DEFLATE if
// the length is shorter than the expanded block, or the original bytes if equal.
struct PackageHeader {
  uint32_t magic, version, size, image_version;
  CacheHeader game;
};
static_assert(sizeof(CacheHeader) == 112 && sizeof(PackageHeader) == 128);

}  // namespace arclet::j2me
