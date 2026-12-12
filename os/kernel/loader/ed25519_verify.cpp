#include "kernel/loader/ed25519_verify.h"

#include <string.h>

// Verification works on public data only, so it need not be constant-time: it uses a
// joint double-scalar loop, and the limb products are 32x32->64 (fast on Xtensa).
#pragma GCC optimize("O2")

namespace arclet::ed25519 {

namespace {
typedef int64_t gf[16];
typedef uint8_t u8;

gf gf0 = {0}, gf1 = {1}, D, D2, X, Y, I;
bool g_ready = false;

void set(gf r, const gf a) { for (int i = 0; i < 16; i++) r[i] = a[i]; }
void car(gf o) {
  for (int i = 0; i < 16; i++) {
    o[i] += (int64_t(1) << 16);
    const int64_t c = o[i] >> 16;
    o[(i + 1) * (i < 15)] += c - 1 + 37 * (c - 1) * (i == 15);
    o[i] -= c << 16;
  }
}
void sel(gf p, gf q, int b) {
  const int64_t c = ~(int64_t(b) - 1);
  for (int i = 0; i < 16; i++) { const int64_t t = c & (p[i] ^ q[i]); p[i] ^= t; q[i] ^= t; }
}
void pack(u8 *o, const gf n) {
  gf m, t;
  set(t, n);
  car(t); car(t); car(t);
  for (int j = 0; j < 2; j++) {
    m[0] = t[0] - 0xffed;
    for (int i = 1; i < 15; i++) { m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1); m[i - 1] &= 0xffff; }
    m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
    const int b = int((m[15] >> 16) & 1);
    m[14] &= 0xffff;
    sel(t, m, 1 - b);
  }
  for (int i = 0; i < 16; i++) { o[2 * i] = u8(t[i] & 0xff); o[2 * i + 1] = u8(t[i] >> 8); }
}
bool neq(const gf a, const gf b) { u8 c[32], d[32]; pack(c, a); pack(d, b); return memcmp(c, d, 32) != 0; }
u8 par(const gf a) { u8 d[32]; pack(d, a); return d[0] & 1; }
void unpack(gf o, const u8 *n) { for (int i = 0; i < 16; i++) o[i] = n[2 * i] + (int64_t(n[2 * i + 1]) << 8); o[15] &= 0x7fff; }
void A(gf o, const gf a, const gf b) { for (int i = 0; i < 16; i++) o[i] = a[i] + b[i]; }
void Z(gf o, const gf a, const gf b) { for (int i = 0; i < 16; i++) o[i] = a[i] - b[i]; }
void M(gf o, const gf a, const gf b) {
  int64_t t[31] = {0};
  for (int i = 0; i < 16; i++) {
    const int32_t ai = int32_t(a[i]);
    for (int j = 0; j < 16; j++) t[i + j] += int64_t(ai) * int32_t(b[j]);
  }
  for (int i = 0; i < 15; i++) t[i] += 38 * t[i + 16];
  for (int i = 0; i < 16; i++) o[i] = t[i];
  car(o); car(o);
}
void S(gf o, const gf a) { M(o, a, a); }
// o = a^e, e little-endian 32 bytes
void powe(gf o, const gf a, const u8 e[32]) {
  gf r; set(r, gf1);
  for (int i = 255; i >= 0; i--) { S(r, r); if ((e[i / 8] >> (i & 7)) & 1) M(r, r, a); }
  set(o, r);
}
void inv(gf o, const gf a) {  // a^(p-2)
  u8 e[32]; memset(e, 0xff, 32); e[0] = 0xeb; e[31] = 0x7f;
  powe(o, a, e);
}
void pow2523(gf o, const gf a) {  // a^((p-5)/8) = a^(2^252-3)
  u8 e[32]; memset(e, 0xff, 32); e[0] = 0xfd; e[31] = 0x0f;
  powe(o, a, e);
}
void small(gf o, int64_t v) { set(o, gf0); o[0] = v & 0xffff; o[1] = v >> 16; }

void padd(gf p[4], gf q[4]) {
  gf a, b, c, d, t, e, f, g, h;
  Z(a, p[1], p[0]); Z(t, q[1], q[0]); M(a, a, t);
  A(b, p[0], p[1]); A(t, q[0], q[1]); M(b, b, t);
  M(c, p[3], q[3]); M(c, c, D2);
  M(d, p[2], q[2]); A(d, d, d);
  Z(e, b, a); Z(f, d, c); A(g, d, c); A(h, b, a);
  M(p[0], e, f); M(p[1], h, g); M(p[2], g, f); M(p[3], e, h);
}
void ppack(u8 *r, gf p[4]) {
  gf tx, ty, zi;
  inv(zi, p[2]); M(tx, p[0], zi); M(ty, p[1], zi);
  pack(r, ty);
  r[31] ^= u8(par(tx) << 7);
}
int unpackneg(gf r[4], const u8 p[32]) {
  gf t, chk, num, den, den2, den4, den6;
  set(r[2], gf1);
  unpack(r[1], p);
  S(num, r[1]); M(den, num, D); Z(num, num, r[2]); A(den, r[2], den);
  S(den2, den); S(den4, den2); M(den6, den4, den2); M(t, den6, num); M(t, t, den);
  pow2523(t, t); M(t, t, num); M(t, t, den); M(t, t, den); M(r[0], t, den);
  S(chk, r[0]); M(chk, chk, den);
  if (neq(chk, num)) M(r[0], r[0], I);
  S(chk, r[0]); M(chk, chk, den);
  if (neq(chk, num)) return -1;
  if (par(r[0]) == (p[31] >> 7)) Z(r[0], gf0, r[0]);
  M(r[3], r[0], r[1]);
  return 0;
}

const int64_t Lc[32] = {0xed, 0xd3, 0xf5, 0x5c, 0x1a, 0x63, 0x12, 0x58, 0xd6, 0x9c, 0xf7, 0xa2, 0xde, 0xf9, 0xde, 0x14,
                        0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10};
void modL(u8 *r, int64_t x[64]) {
  int64_t carry;
  int i, j;
  for (i = 63; i >= 32; --i) {
    carry = 0;
    for (j = i - 32; j < i - 12; ++j) {
      x[j] += carry - 16 * x[i] * Lc[j - (i - 32)];
      carry = (x[j] + 128) >> 8;
      x[j] -= carry * 256;
    }
    x[j] += carry;
    x[i] = 0;
  }
  carry = 0;
  for (j = 0; j < 32; j++) { x[j] += carry - (x[31] >> 4) * Lc[j]; carry = x[j] >> 8; x[j] &= 255; }
  for (j = 0; j < 32; j++) x[j] -= carry * Lc[j];
  for (i = 0; i < 32; i++) { x[i + 1] += x[i] >> 8; r[i] = u8(x[i] & 255); }
}
void reduce(u8 *r) {
  int64_t x[64];
  for (int i = 0; i < 64; i++) x[i] = r[i];
  for (int i = 0; i < 64; i++) r[i] = 0;
  modL(r, x);
}

// Curve constants from their definitions.
void init() {
  if (g_ready) return;
  gf t, n121665, n121666, four, five;
  small(n121665, 121665); small(n121666, 121666);
  inv(t, n121666); M(t, t, n121665); Z(D, gf0, t);  // d = -121665/121666
  A(D2, D, D);
  gf two; small(two, 2);
  u8 e[32]; memset(e, 0xff, 32); e[0] = 0xfb; e[31] = 0x1f;  // (p-1)/4 = 2^253 - 5
  powe(I, two, e);                                          // sqrt(-1)
  small(four, 4); small(five, 5);
  inv(t, five); M(Y, four, t);                              // y = 4/5
  u8 yb[32]; pack(yb, Y);                                   // sign bit 0: x even
  gf r[4];
  unpackneg(r, yb);
  Z(X, gf0, r[0]);
  g_ready = true;
}
}  // namespace

bool verify(const uint8_t pub[32], const uint8_t *msg, size_t len, const uint8_t sig[64], Sha512Fn sha512) {
  u8 h[64];
  sha512(sig, 32, pub, 32, msg, len, h);
  return verifyChallenge(pub, sig, h);
}

bool verifyChallenge(const uint8_t pub[32], const uint8_t sig[64], uint8_t h[64]) {
  init();
  // s must be < L
  for (int i = 31; i >= 0; i--) {
    if (sig[32 + i] < Lc[i]) break;
    if (sig[32 + i] > Lc[i]) return false;
    if (i == 0) return false;
  }
  gf p[4], q[4], b[4], qb[4];
  if (unpackneg(q, pub)) return false;  // q = -A
  reduce(h);
  // p = h*(-A) + s*B, both scalars in one pass (Straus): 256 doublings, about 190 additions.
  set(b[0], X); set(b[1], Y); set(b[2], gf1); M(b[3], X, Y);
  for (int i = 0; i < 4; i++) set(qb[i], q[i]);
  padd(qb, b);
  set(p[0], gf0); set(p[1], gf1); set(p[2], gf1); set(p[3], gf0);
  const u8 *s = sig + 32;
  for (int i = 255; i >= 0; --i) {
    padd(p, p);
    const int hb = (h[i / 8] >> (i & 7)) & 1, sb = (s[i / 8] >> (i & 7)) & 1;
    if (hb && sb) padd(p, qb);
    else if (hb) padd(p, q);
    else if (sb) padd(p, b);
  }
  u8 t[32];
  ppack(t, p);
  return memcmp(t, sig, 32) == 0;
}

}  // namespace arclet::ed25519
