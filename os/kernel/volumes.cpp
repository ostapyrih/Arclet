#include "kernel/volumes.h"
#include <algorithm>
#include <cstring>

namespace arclet::volumes {
namespace {
constexpr const char *keys[] = {"sd_games", "sd_apps", "sd_saves"};
// Keep a marker so an absent card never silently forks an existing save.
std::string marker(const std::string &path) {
  return path.rfind("/saves", 0) == 0 ? path + ".sd" : "";
}
}  // namespace

bool prefersCard(Type type) { return type==Games ? gamePolicy()==GamePolicy::SD : hal::kv::getInt(keys[type], 0) == 1; }

bool setDefault(Type type, bool sd) {
  if (sd && !disk(true).mounted()) return false;
  if(type==Games) return setGamePolicy(sd ? GamePolicy::SD : GamePolicy::Internal);
  hal::kv::setInt(keys[type], sd);
  return prefersCard(type) == sd;
}

hal::Fs &target(Type type, const std::string &path) {
  if (disk(false).exists(path.c_str())) return disk(false);
  if (disk(true).exists(path.c_str()) ||
      (type == Saves && disk(false).exists(marker(path).c_str()))) return disk(true);
  return disk(prefersCard(type));
}

bool copy(hal::Fs &src, const std::string &from, hal::Fs &dst, const std::string &to, uint32_t size) {
  if (!size || !dst.mounted() || dst.usedBytes() + size + 8192 > dst.totalBytes()) return false;
  struct File {
    FILE *f;
    ~File() { if (f) fclose(f); }
    bool exact(uint32_t n) {
      return f && !fseek(f, 0, SEEK_END) && ftell(f) == long(n) && !fseek(f, 0, SEEK_SET);
    }
  };
  File source{src.openRead(from.c_str())};
  auto read = [](void *ctx, uint8_t *data, size_t n) {
    return fread(data, 1, n, static_cast<FILE *>(ctx)) == n;
  };
  if (!source.exact(size) || !dst.writeStreamAtomic(to.c_str(), size, read, source.f)) return false;
  auto verified = [&]() {
    File dest{dst.openRead(to.c_str())};
    if (!source.exact(size) || !dest.exact(size)) return false;
    uint8_t a[hal::kFileStreamChunk], b[sizeof a];
    for (uint32_t pos = 0; pos < size;) {
      const auto n = std::min<uint32_t>(sizeof a, size - pos);
      if (!read(source.f, a, n) || !read(dest.f, b, n) || memcmp(a, b, n)) return false;
      pos += n;
    }
    return true;
  };
  if (verified()) return true;
  dst.remove(to.c_str());
  return false;
}

bool move(bool fromCard, const std::string &path, uint32_t size) {
  auto &src = disk(fromCard);
  auto &dst = disk(!fromCard);
  if (!src.mounted() || !dst.mounted() || dst.exists(path.c_str())) return false;
  dst.mkdir(path.substr(0, path.rfind('/')).c_str());
  if (!copy(src, path, dst, path, size)) return false;
  const auto tag = marker(path);
  if ((!fromCard && !tag.empty() && !src.writeAtomic(tag.c_str(), "1", 1)) ||
      !src.remove(path.c_str())) {
    dst.remove(path.c_str());
    return false;
  }
  if (fromCard && !tag.empty()) dst.remove(tag.c_str());
  return true;
}

bool remove(bool fromCard, const std::string &path) {
  if (!disk(fromCard).remove(path.c_str())) return false;
  const auto tag = marker(path);
  if (!tag.empty()) disk(false).remove(tag.c_str());
  return true;
}
}  // namespace arclet::volumes
