#include "image_out.h"

#include <stdio.h>
#include <zlib.h>

namespace sim {

namespace {
void be32(std::vector<uint8_t> &v, uint32_t x) {
  for (int i = 3; i >= 0; i--) v.push_back(uint8_t(x >> (8 * i)));
}
void chunk(FILE *f, const char *type, const std::vector<uint8_t> &data) {
  std::vector<uint8_t> c;
  be32(c, uint32_t(data.size()));
  c.insert(c.end(), type, type + 4);
  c.insert(c.end(), data.begin(), data.end());
  be32(c, uint32_t(crc32(crc32(0, nullptr, 0), c.data() + 4, uInt(c.size() - 4))));
  fwrite(c.data(), 1, c.size(), f);
}
}  // namespace

bool writePng(const std::string &path, int w, int h, const std::vector<uint16_t> &px) {
  std::vector<uint8_t> raw;
  raw.reserve(size_t(h) * (w * 3 + 1));
  for (int y = 0; y < h; y++) {
    raw.push_back(0);
    for (int x = 0; x < w; x++) {
      const uint16_t c = px[size_t(y) * w + x];
      const uint8_t r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
      raw.push_back(uint8_t(r << 3 | r >> 2));
      raw.push_back(uint8_t(g << 2 | g >> 4));
      raw.push_back(uint8_t(b << 3 | b >> 2));
    }
  }
  uLongf zlen = compressBound(uLong(raw.size()));
  std::vector<uint8_t> z(zlen);
  if (compress2(z.data(), &zlen, raw.data(), uLong(raw.size()), 9) != Z_OK) return false;
  z.resize(zlen);
  FILE *f = fopen(path.c_str(), "wb");
  if (!f) return false;
  fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
  std::vector<uint8_t> ihdr;
  be32(ihdr, uint32_t(w));
  be32(ihdr, uint32_t(h));
  ihdr.insert(ihdr.end(), {8, 2, 0, 0, 0});  // 8-bit RGB
  chunk(f, "IHDR", ihdr);
  chunk(f, "IDAT", z);
  chunk(f, "IEND", {});
  fclose(f);
  return true;
}

bool writeWav(const std::string &path, const std::vector<int16_t> &pcm, int rate) {
  FILE *f = fopen(path.c_str(), "wb");
  if (!f) return false;
  auto le32 = [&](uint32_t x) { fwrite(&x, 4, 1, f); };
  auto le16 = [&](uint16_t x) { fwrite(&x, 2, 1, f); };
  const uint32_t bytes = uint32_t(pcm.size() * 2);
  fwrite("RIFF", 1, 4, f); le32(36 + bytes); fwrite("WAVEfmt ", 1, 8, f);
  le32(16); le16(1); le16(1); le32(uint32_t(rate)); le32(uint32_t(rate) * 2); le16(2); le16(16);
  fwrite("data", 1, 4, f); le32(bytes);
  fwrite(pcm.data(), 2, pcm.size(), f);
  fclose(f);
  return true;
}

}  // namespace sim
