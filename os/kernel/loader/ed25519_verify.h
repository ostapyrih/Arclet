// Ed25519 signature check (RFC 8032), verify only. Field/point code in the
// TweetNaCl style (public domain); curve constants are derived at start-up
// instead of being typed in. SHA-512 comes from the platform (sha512 hook).
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace arclet::ed25519 {
// out = SHA-512 of the concatenation of up to 3 parts (the platform provides it).
using Sha512Fn = void (*)(const uint8_t *a, size_t an, const uint8_t *b, size_t bn, const uint8_t *c,
                          size_t cn, uint8_t out[64]);
bool verify(const uint8_t pub[32], const uint8_t *msg, size_t len, const uint8_t sig[64], Sha512Fn sha512);
// challenge must be SHA-512(R || pub || message). Reduced in place.
bool verifyChallenge(const uint8_t pub[32], const uint8_t sig[64], uint8_t challenge[64]);
}
