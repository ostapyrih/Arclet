#include "vm/zip.h"

#include <string.h>

#include "vm/inflate.h"

namespace arclet::j2me {

namespace {
uint16_t u16(const uint8_t *p) { return uint16_t(p[0] | (p[1] << 8)); }
uint32_t u32(const uint8_t *p) { return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24); }
}  // namespace

bool Zip::open(const uint8_t *data, size_t size) {
  data_ = data;
  size_ = size;
  entries_.clear();
  if (size < 22) return false;
  // End of central directory: 22 bytes plus a comment of up to 64 KB, at the end.
  size_t eocd = size - 22;
  const size_t stop = size > 22 + 0xFFFF ? size - 22 - 0xFFFF : 0;
  for (;; eocd--) {
    if (u32(data + eocd) == 0x06054b50) break;
    if (eocd == stop) return false;
  }
  const uint16_t count = u16(data + eocd + 10);
  const uint32_t dir_size = u32(data + eocd + 12), dir = u32(data + eocd + 16);
  if (dir > size || dir_size > size - dir) return false;
  size_t p = dir;
  entries_.reserve(count);
  for (uint16_t i = 0; i < count; i++) {
    if (p + 46 > size || u32(data + p) != 0x02014b50) return false;
    ZipEntry e;
    e.method = u16(data + p + 10);
    e.crc = u32(data + p + 16);
    e.packed = u32(data + p + 20);
    e.size = u32(data + p + 24);
    const uint16_t name_len = u16(data + p + 28), extra = u16(data + p + 30), comment = u16(data + p + 32);
    e.header = u32(data + p + 42);
    if (p + 46 + name_len > size) return false;
    e.name.assign(reinterpret_cast<const char *>(data + p + 46), name_len);
    p += 46 + name_len + extra + comment;
    if (!e.name.empty() && e.name.back() == '/') continue;  // a folder
    entries_.push_back(std::move(e));
  }
  return true;
}

const ZipEntry *Zip::find(const std::string &name) const {
  for (const auto &e : entries_)
    if (e.name == name) return &e;
  return nullptr;
}

bool Zip::read(const ZipEntry &e, std::vector<uint8_t> &out) const {
  if (e.header > size_ || size_ - e.header < 30 || u32(data_ + e.header) != 0x04034b50) return false;
  // The local header has its own name and extra field lengths.
  const size_t start = size_t(e.header) + 30 + u16(data_ + e.header + 26) + u16(data_ + e.header + 28);
  if (start > size_ || e.packed > size_ - start) return false;
  out.assign(e.size, 0);
  const uint8_t *src = data_ + start;
  if (e.method == 0) {
    if (e.packed != e.size) return false;
    if (e.size) memcpy(out.data(), src, e.size);
  } else if (e.method == 8) {
    if (!inflate(src, e.packed, out.data(), e.size)) return false;
  } else {
    return false;
  }
  return crc32(out.data(), out.size()) == e.crc;
}

}  // namespace arclet::j2me
