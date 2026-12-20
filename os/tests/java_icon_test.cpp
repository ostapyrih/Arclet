// Real Java package installer, library and volume code on the existing host HAL.
#define ARCLET_TEST_JAVA_INSTALL
#define main unused_profiles_main
#include "profiles_test.cpp"
#undef main
#include "apps/j2me/cache.h"
#include "apps/j2me/vm/inflate.h"
#include "apps/j2me/vm/program.h"

namespace arclet::hal {
// Stub the inactive system slot, not the installer or installed library.
namespace ota {
uint32_t slotSize() { return 1 << 20; }
bool spareRead(uint32_t, void *, size_t) { return false; }
bool spareAcquire() { return false; }
void spareRelease() {}
bool spareWrite(uint32_t, const void *, size_t) { return false; }
}
}

namespace {
using namespace j2me;

std::vector<uint8_t> package(uint8_t suite, uint8_t build) {
  constexpr uint32_t size = 512;
  ImageHeader img{};
  img.magic = kImageMagic;
  img.version = kImageVersion;
  img.size = size;
  uint8_t image[size] = {};
  memcpy(image, &img, sizeof img);
  image[size - 1] = build;
  PackageHeader h{};
  h.magic = kPackageMagic;
  h.version = kPackageVersion;
  h.size = sizeof h + sizeof size + size;
  h.image_version = kImageVersion;
  h.game.magic = kCacheMagic;
  h.game.version = kCacheVersion;
  h.game.image_size = size;
  h.game.image_crc = crc32(image, size);
  h.game.jar_crc = 100 + build;
  strcpy(h.game.name, "Same visible name");
  strcpy(h.game.vendor, "An author");
  strcpy(h.game.version_str, "1.0");
  h.game.has_suite_id = 1;
  h.game.suite_id[0] = suite;
  std::vector<uint8_t> data(h.size);
  memcpy(data.data(), &h, sizeof h);
  memcpy(data.data() + sizeof h, &size, sizeof size);
  memcpy(data.data() + sizeof h + sizeof size, image, size);
  return data;
}

imported::Install install(const std::vector<uint8_t> &data, const char *id,
                           const std::vector<uint8_t> &art = {}, bool interrupt = false,
                           imported::Runtime runtime = imported::Runtime::JavaMe) {
  struct In { const std::vector<uint8_t> &data; size_t off; bool interrupt; } in{data, 0, interrupt};
  return imported::install(runtime, data.size(), [](void *ctx, uint8_t *dst, size_t size) {
    auto &in = *static_cast<In *>(ctx);
    if ((in.off >= sizeof(PackageHeader) && in.interrupt) || size > in.data.size() - in.off) return false;
    memcpy(dst, in.data.data() + in.off, size);
    in.off += size;
    return true;
  }, &in, {id, nullptr, &art}).status;
}
}

int main() {
  using imported::Install;
  const char *a = "java-0100000000000000", *b = "java-0200000000000000",
             *c = "java-0300000000000000";
  const std::string path = std::string("/games/") + a + ".j2p";
  const std::string side = path + ".ico";
  std::vector<uint8_t> red(256), green(256);
  for (int i = 0; i < 128; ++i) { red[i] = 224; green[i] = 28; }
  const auto av1 = package(1, 1), bv1 = package(2, 1), cv1 = package(3, 1), av2 = package(1, 2);
  assert(install(av1, a, green, false, imported::Runtime::Unknown) == Install::Invalid);
  auto badMagic = av1;
  memcpy(badMagic.data(), "ACL0", 4);
  assert(install(badMagic, a) == Install::Invalid);  // native bytes cannot become an imported game
  assert(install(std::vector<uint8_t>(av1.begin(), av1.begin() + 125), a) == Install::Invalid);
  auto legacy = package(4, 3);
  PackageHeader h{};
  memcpy(&h, legacy.data(), sizeof h);
  h.game.has_suite_id = 0;
  memcpy(legacy.data(), &h, sizeof h);
  assert(install(legacy, "java-00000067") == Install::Ok);  // unchanged old RMS/save ID
  assert(install(av1, b, green) == Install::Invalid);
  assert(install(av1, a, red) == Install::Ok);
  assert(install(bv1, b, green) == Install::Ok);
  assert(install(cv1, nullptr) == Install::Ok); // raw/USB-compatible bytes
  assert(hal::storage.files.at(path) == av1);
  assert(hal::storage.files.at(side).size() == 260);
  library::scan();  // same cold scan used at boot; no identity state or network
  assert(library::find(a) && library::find(b) && library::find(c) && library::icon(c).empty());
  assert(library::find(a)->runtime == imported::Runtime::JavaMe &&
         library::find("java-00000067")->runtime == imported::Runtime::JavaMe);
  assert(std::string(library::find(a)->manifest.title_en) == library::find(b)->manifest.title_en);
  assert(library::icon(a) == red && library::icon(b) == green);
  auto wrong = av2;
  wrong.back() ^= 1;
  assert(install(wrong, a, green) == Install::Invalid);
  auto extra = av2;
  extra.push_back(1);
  assert(install(extra, a) == Install::Invalid);
  assert(install(av2, a, green, true) == Install::Interrupted);
  hal::storage.failPublish = true;
  assert(install(av2, a, green) == Install::WriteFailed);
  hal::storage.failPublish = false;
  assert(library::icon(a) == red);

  const auto oldSide = hal::storage.files.at(side);
  assert(install(av2, a, green) == Install::Ok);
  library::scan();
  assert(library::icon(a) == green && library::icon(b) == green);
  const auto newSide = hal::storage.files.at(side);
  hal::storage.files[side] = oldSide; // reset between package replacement and writing art
  assert(library::icon(a).empty());
  hal::storage.files[side] = newSide;
  hal::storage.files[side][12] ^= 1;
  assert(library::icon(a).empty()); // corrupt pixel
  hal::storage.files[side] = newSide;
  hal::storage.files[side].push_back(42);
  assert(library::icon(a).empty()); // oversized sidecar
  hal::storage.files[side] = newSide;
  assert(volumes::move(false, path, av2.size()));
  imported::moveIcon(*library::find(a));
  library::scan();
  assert(library::find(a)->card && library::icon(a) == green);
  assert(!hal::storage.exists(side.c_str()) && hal::card.exists(side.c_str()));
  assert(library::remove(a) && !hal::card.exists(side.c_str()) && !library::find(a));
  assert(install(av1, nullptr, red) == Install::Ok);
  library::scan();
  assert(library::icon(a) == red);
  assert(install(av2, nullptr) == Install::Ok); // raw update keeps validated art for that suite
  library::scan();
  assert(library::icon(a) == red && library::icon(b) == green);
  puts("ok   Java import art: offline rescan, duplicate names, update, bad package, moved/deleted, raw fallback");
}
