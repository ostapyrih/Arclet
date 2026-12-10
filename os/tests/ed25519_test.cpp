// Host test: the C verifier against signatures made by sdk/tools/ed25519.py.
// Build: c++ -std=c++17 -I os os/tests/ed25519_test.cpp os/kernel/loader/ed25519_verify.cpp os/kernel/loader/sha512.cpp
// Run:   python3 os/tests/run_ed25519.py
#include <stdio.h>
#include <string.h>
#include <vector>

#include "kernel/loader/ed25519_verify.h"
#include "kernel/loader/sha512.h"

// The verifier uses our own SHA-512 (the firmware's), checked against Python's hashlib:
// argv[1] holds the reference digests, one per message length below.
static void sha(const uint8_t *a, size_t an, const uint8_t *b, size_t bn, const uint8_t *c, size_t cn, uint8_t out[64]) {
  arclet::Sha512 x;
  x.init(); x.update(a, an); x.update(b, bn); x.update(c, cn); x.final(out);
}
static std::vector<uint8_t> hex(const char *s);
static int checkSha(const char *refs) {
  const std::vector<uint8_t> all = hex(refs);
  size_t k = 0;
  int fails = 0;
  std::vector<uint8_t> m;
  for (size_t n = 0; n < 700; n += 37) {
    while (m.size() < n) m.push_back(uint8_t(m.size() * 131 + 7));
    uint8_t mine[64];
    sha(m.data(), n / 3, m.data() + n / 3, n - n / 3, nullptr, 0, mine);
    if (k + 64 > all.size() || memcmp(mine, all.data() + k, 64)) { printf("sha512 mismatch at %zu bytes\n", n); fails++; }
    k += 64;
  }
  return fails;
}
static std::vector<uint8_t> hex(const char *s) {
  std::vector<uint8_t> v;
  for (; s[0] && s[1]; s += 2) { unsigned x; sscanf(s, "%2x", &x); v.push_back(uint8_t(x)); }
  return v;
}
int main(int argc, char **argv) {
  if (argc < 2) return 2;
  int fails = checkSha(argv[1]);
  for (int i = 2; i + 3 < argc + 1; i += 4) {  // pub msg sig expect
    auto pub = hex(argv[i]), msg = hex(argv[i + 1]), sig = hex(argv[i + 2]);
    const bool want = argv[i + 3][0] == '1';
    const bool got = arclet::ed25519::verify(pub.data(), msg.data(), msg.size(), sig.data(), sha);
    if (got != want) { printf("case %d: got %d want %d\n", (i - 2) / 4, got, want); fails++; }
  }
  printf("%s (%d cases)\n", fails ? "FAIL" : "ok", (argc - 2) / 4);
  return fails != 0;
}
