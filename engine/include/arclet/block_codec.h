#pragma once

#include <stdint.h>
#include <string.h>

namespace arclet::block_codec {

struct Match {
  unsigned count = 0, distance = 0;
};

inline Match findMatch(const uint8_t *src, unsigned size, unsigned pos) {
  Match best;
  for (unsigned distance = 1; distance <= pos; ++distance) {
    unsigned count = 0;
    while (pos + count < size && src[pos + count] == src[pos + count - distance])
      ++count;
    if (count > best.count) best = {count, distance};
    if (pos + count == size) break;
  }
  return best;
}

// Blocks are at most 128 bytes. A high control bit marks a back-reference.
// A return value of size means the caller should store the original bytes.
inline unsigned encode(const uint8_t *src, unsigned size, uint8_t *dst) {
  unsigned in = 0, out = 0;
  while (in < size) {
    const Match match = findMatch(src, size, in);
    if (match.count >= 3) {
      if (out + 2 >= size) return size;
      dst[out++] = 0x80 | (match.count - 1);
      dst[out++] = match.distance;
      in += match.count;
    } else {
      const unsigned start = in;
      do {
        ++in;
      } while (in < size && findMatch(src, size, in).count < 3);
      const unsigned count = in - start;
      if (out + 1 + count >= size) return size;
      dst[out++] = count - 1;
      memcpy(dst + out, src + start, count);
      out += count;
    }
  }
  return out;
}

inline bool decode(const uint8_t *src, unsigned size, uint8_t *dst, unsigned length) {
  unsigned in = 0, out = 0;
  while (in < size) {
    const unsigned control = src[in++];
    const unsigned count = (control & 0x7f) + 1;
    if (count > length - out) return false;
    if (control & 0x80) {
      if (in == size) return false;
      const unsigned distance = src[in++];
      if (!distance || distance > out) return false;
      for (unsigned i = 0; i < count; ++i) dst[out + i] = dst[out + i - distance];
    } else {
      if (count > size - in) return false;
      memcpy(dst + out, src + in, count);
      in += count;
    }
    out += count;
  }
  return out == length;
}

}  // namespace arclet::block_codec
