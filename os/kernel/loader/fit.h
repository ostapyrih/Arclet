#pragma once
// The one rule that decides whether a package can run on this console (PLAN 4.2).
// The loader, the game library and every installer read it from the package's own
// segment table and its ACMP compatibility record; the Store applies the same rule
// to the catalog facts that the publisher read from the same bytes.
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <arclet/arc_format.h>

#include "kernel/native_abi.h"

namespace arclet::loader {

enum class Misfit : uint8_t {
  None,
  Truncated,  // the segment table does not fit in the package
  WrongArch,  // no code for this chip
  Abi,        // built for another native ABI
  System,     // needs a newer Arclet OS (ACMP minimum)
};

constexpr uint32_t kAcmpMagic = 0x504D4341u;  // "ACMP"
constexpr uint32_t kAcmpBytes = 60;

// "0.1.52" -> 0x000134; the format of every version the kernel compares.
constexpr uint32_t packVersion(const char *s) {
  uint32_t v = 0, part = 0;
  for (; *s; ++s) {
    if (*s == '.') v = v << 8 | part, part = 0;
    else if (*s >= '0' && *s <= '9') part = part * 10 + uint32_t(*s - '0');
    else break;
  }
  return v << 8 | part;
}

struct Fit {
  ArcSegment segment = {};  // the one for `arch` (arch 0 = none)
  uint32_t min_system = 0;  // ACMP minimum Arclet OS; 0 = no record (built before SDK 0.1.6)
  Misfit misfit = Misfit::None;
};

// read(offset, out, len) -> bool. `limit` is where the signed bytes end (or the file size).
// The ACMP record sits right after the last segment body, aligned to 4.
template <class Read>
Fit fit(const ArcHeader &h, size_t limit, uint8_t arch, uint32_t system_version, Read read) {
  Fit f;
  auto in = [&](uint64_t off, uint64_t n) { return off <= limit && n <= limit - off; };
  if (h.segment_count > 8 || !in(h.segment_offset, uint64_t(h.segment_count) * sizeof(ArcSegment))) {
    f.misfit = Misfit::Truncated;
    return f;
  }
  uint64_t end = 0;
  for (uint32_t i = 0; i < h.segment_count; ++i) {
    ArcSegment s;
    if (!read(h.segment_offset + i * sizeof s, &s, sizeof s)) {
      f.misfit = Misfit::Truncated;
      return f;
    }
    if (s.arch == arch) f.segment = s;
    const uint64_t e = (uint64_t(s.offset) + s.text_size + s.data_size + uint64_t(s.reloc_count) * 4 + 3) & ~uint64_t(3);
    if (e > end) end = e;
  }
  uint8_t r[kAcmpBytes];
  uint32_t magic = 0;
  uint16_t schema = 0, length = 0, minimum[3];
  if (end && in(end, kAcmpBytes) && read(size_t(end), r, sizeof r)) {
    memcpy(&magic, r, 4);
    memcpy(&schema, r + 4, 2);
    memcpy(&length, r + 6, 2);
    memcpy(minimum, r + 14, 6);
    if (magic == kAcmpMagic && schema == 1 && length == kAcmpBytes && minimum[0] < 256 && minimum[1] < 256 &&
        minimum[2] < 256)
      f.min_system = uint32_t(minimum[0]) << 16 | uint32_t(minimum[1]) << 8 | minimum[2];
  }
  if (!f.segment.arch) f.misfit = Misfit::WrongArch;
  else if (!native_abi::accepts(f.segment.abi_major, f.segment.abi_minor)) f.misfit = Misfit::Abi;
  else if (f.min_system > system_version) f.misfit = Misfit::System;
  return f;
}

}  // namespace arclet::loader
