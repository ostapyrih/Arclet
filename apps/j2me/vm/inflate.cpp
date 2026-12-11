#include "vm/inflate.h"

#include <string.h>

namespace arclet::j2me {

namespace {

constexpr int kMaxBits = 15;

struct Bits {
  const uint8_t *in;
  size_t size, pos = 0;
  uint32_t buf = 0;
  int count = 0;
  bool over = false;  // read past the end

  uint32_t get(int n) {  // n <= 16
    while (count < n) {
      uint32_t b = 0;
      if (pos < size) b = in[pos++];
      else over = true;
      buf |= b << count;
      count += 8;
    }
    const uint32_t v = buf & ((1u << n) - 1);
    buf >>= n;
    count -= n;
    return v;
  }
  void byteAlign() {  // drop the partial byte; whole bytes already fetched go back
    pos -= size_t(count >> 3);
    buf = 0;
    count = 0;
  }
};

// Canonical Huffman code: how many codes of each length, and the symbols in code order.
struct Huffman {
  uint16_t count[kMaxBits + 1];
  uint16_t symbol[288];
};

// Builds the code from code lengths. False if the lengths over-subscribe the code;
// incomplete codes are allowed (a single distance code is common).
bool build(Huffman &h, const uint8_t *lengths, int n) {
  memset(h.count, 0, sizeof h.count);
  for (int i = 0; i < n; i++) h.count[lengths[i]]++;
  h.count[0] = 0;
  int left = 1;
  for (int len = 1; len <= kMaxBits; len++) {
    left <<= 1;
    left -= h.count[len];
    if (left < 0) return false;
  }
  uint16_t offs[kMaxBits + 1];
  offs[1] = 0;
  for (int len = 1; len < kMaxBits; len++) offs[len + 1] = uint16_t(offs[len] + h.count[len]);
  for (int i = 0; i < n; i++)
    if (lengths[i]) h.symbol[offs[lengths[i]]++] = uint16_t(i);
  return true;
}

// One symbol, reading the code bit by bit (codes are stored most significant bit first).
int decode(Bits &b, const Huffman &h) {
  int code = 0, first = 0, index = 0;
  for (int len = 1; len <= kMaxBits; len++) {
    code |= int(b.get(1));
    const int c = h.count[len];
    if (code - c < first) return h.symbol[index + (code - first)];
    index += c;
    first += c;
    first <<= 1;
    code <<= 1;
    if (b.over) return -1;
  }
  return -1;
}

const uint16_t kLenBase[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                               31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
const uint8_t kLenExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
const uint16_t kDistBase[30] = {1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
                                193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
const uint8_t kDistExtra[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

struct Out {
  uint8_t *p;
  size_t size, pos = 0;
};

bool codes(Bits &b, Out &o, const Huffman &lit, const Huffman &dist) {
  for (;;) {
    const int sym = decode(b, lit);
    if (sym < 0) return false;
    if (sym < 256) {
      if (o.pos >= o.size) return false;
      o.p[o.pos++] = uint8_t(sym);
    } else if (sym == 256) {
      return true;
    } else {
      const int li = sym - 257;
      if (li >= 29) return false;
      const size_t len = kLenBase[li] + b.get(kLenExtra[li]);
      const int ds = decode(b, dist);
      if (ds < 0 || ds >= 30) return false;
      const size_t d = kDistBase[ds] + b.get(kDistExtra[ds]);
      if (d > o.pos || len > o.size - o.pos) return false;
      for (size_t i = 0; i < len; i++, o.pos++) o.p[o.pos] = o.p[o.pos - d];  // may overlap
    }
    if (b.over) return false;
  }
}

bool stored(Bits &b, Out &o) {
  b.byteAlign();
  if (b.size - b.pos < 4) return false;
  const uint32_t len = b.in[b.pos] | (b.in[b.pos + 1] << 8);
  const uint32_t nlen = b.in[b.pos + 2] | (b.in[b.pos + 3] << 8);
  b.pos += 4;
  if (len != (~nlen & 0xFFFF) || b.size - b.pos < len || o.size - o.pos < len) return false;
  memcpy(o.p + o.pos, b.in + b.pos, len);
  b.pos += len;
  o.pos += len;
  return true;
}

bool fixed(Bits &b, Out &o) {
  static Huffman lit, dist;
  static bool ready = false;
  if (!ready) {
    uint8_t l[288];
    int i = 0;
    for (; i < 144; i++) l[i] = 8;
    for (; i < 256; i++) l[i] = 9;
    for (; i < 280; i++) l[i] = 7;
    for (; i < 288; i++) l[i] = 8;
    build(lit, l, 288);
    for (i = 0; i < 30; i++) l[i] = 5;
    build(dist, l, 30);
    ready = true;
  }
  return codes(b, o, lit, dist);
}

bool dynamic(Bits &b, Out &o) {
  const int nlen = int(b.get(5)) + 257, ndist = int(b.get(5)) + 1, ncode = int(b.get(4)) + 4;
  if (nlen > 286 || ndist > 30) return false;
  static const uint8_t kOrder[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
  uint8_t lengths[320] = {};
  for (int i = 0; i < ncode; i++) lengths[kOrder[i]] = uint8_t(b.get(3));
  Huffman lencode;
  if (!build(lencode, lengths, 19)) return false;
  int i = 0;
  while (i < nlen + ndist) {
    int sym = decode(b, lencode);
    if (sym < 0) return false;
    if (sym < 16) {
      lengths[i++] = uint8_t(sym);
      continue;
    }
    uint8_t v = 0;
    int rep;
    if (sym == 16) {
      if (i == 0) return false;
      v = lengths[i - 1];
      rep = 3 + int(b.get(2));
    } else if (sym == 17) {
      rep = 3 + int(b.get(3));
    } else {
      rep = 11 + int(b.get(7));
    }
    if (i + rep > nlen + ndist) return false;
    while (rep--) lengths[i++] = v;
  }
  if (lengths[256] == 0) return false;  // no end-of-block code
  Huffman lit, dist;
  if (!build(lit, lengths, nlen) || !build(dist, lengths + nlen, ndist)) return false;
  return codes(b, o, lit, dist);
}

}  // namespace

bool inflate(const uint8_t *in, size_t in_size, uint8_t *out, size_t out_size) {
  Bits b{in, in_size};
  Out o{out, out_size};
  for (;;) {
    const uint32_t last = b.get(1), type = b.get(2);
    bool ok;
    switch (type) {
      case 0: ok = stored(b, o); break;
      case 1: ok = fixed(b, o); break;
      case 2: ok = dynamic(b, o); break;
      default: ok = false;
    }
    if (!ok || b.over) return false;
    if (last) return o.pos == out_size;
  }
}

uint32_t crc32(const uint8_t *data, size_t size, uint32_t crc) {
  crc = ~crc;
  for (size_t i = 0; i < size; i++) {
    crc ^= data[i];
    for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
  }
  return ~crc;
}

}  // namespace arclet::j2me
