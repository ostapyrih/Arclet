// Raw DEFLATE decoder (RFC 1951) and CRC-32, for jar files. Our own, small, no tables in RAM
// beyond one block's Huffman codes.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace arclet::j2me {

// Decodes raw DEFLATE data (no zlib or gzip header). True only if the stream is valid and
// produces exactly out_size bytes.
bool inflate(const uint8_t *in, size_t in_size, uint8_t *out, size_t out_size);

uint32_t crc32(const uint8_t *data, size_t size, uint32_t crc = 0);

}  // namespace arclet::j2me
