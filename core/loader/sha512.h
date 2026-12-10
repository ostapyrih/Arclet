// SHA-512 (FIPS 180-4), small and portable: used for Ed25519 module signatures.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace arclet {
struct Sha512 {
  uint64_t h[8];
  uint8_t buf[128];
  uint64_t len;
  void init();
  void update(const uint8_t *p, size_t n);
  void final(uint8_t out[64]);
};
}
