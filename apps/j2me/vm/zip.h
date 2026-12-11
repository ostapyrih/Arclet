// Jar (ZIP) reader: the central directory, stored and deflated entries, CRC checked.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include <string>
#include <vector>

namespace arclet::j2me {

struct ZipEntry {
  std::string name;
  uint32_t header = 0;  // offset of the local header
  uint32_t packed = 0, size = 0, crc = 0;
  uint16_t method = 0;  // 0 stored, 8 deflated
};

class Zip {
 public:
  // The archive stays owned by the caller and must outlive this object.
  bool open(const uint8_t *data, size_t size);
  const std::vector<ZipEntry> &entries() const { return entries_; }
  const ZipEntry *find(const std::string &name) const;
  // Unpacks one entry; false on a damaged entry or a CRC mismatch.
  bool read(const ZipEntry &e, std::vector<uint8_t> &out) const;

 private:
  const uint8_t *data_ = nullptr;
  size_t size_ = 0;
  std::vector<ZipEntry> entries_;
};

}  // namespace arclet::j2me
