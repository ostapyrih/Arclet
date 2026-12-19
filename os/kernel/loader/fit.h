#pragma once
// The one rule that decides whether a package can run on this console (os/abi-1.0.md).
// The loader (every install and every start), the game library, the Store and Studio
// Core all decide by it; sdk/tests/admission in the SDK holds every implementation to
// the same answers. Requirements come from the package's signed manifest and segment
// table, or from the catalog facts the publisher read from the same bytes.
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <arclet/arc_format.h>
#include <arclet/system_api.h>

namespace arclet::loader {

// In the order the rule checks; the first that fails is the answer.
enum class Misfit : uint8_t {
  None,
  Truncated,         // the segment table does not fit in the package
  Format,            // a pre-release (0.x) package, or not a package
  Abi,               // no segment has this ABI major
  WrongArch,         // no code for this chip
  AbiMinor,          // the segment for this chip needs a newer ABI minor
  System,            // min_os is newer than this OS
  Interface,         // a required interface is unknown here (detail: its id)
  InterfaceVersion,  // a required interface's version is newer here (detail: id)
  Panel,             // this panel is not one it runs on
  Canvas,            // its smallest canvas does not fit the panel
  Input,             // a required action, button, axis count or pointer is missing
  Hardware,          // required hardware is missing (detail: ARC_HW_* bits)
};

// "0.2.0" -> 0x000200; the format of every version the kernel compares.
constexpr uint32_t packVersion(const char *s) {
  uint32_t v = 0, part = 0;
  for (; *s; ++s) {
    if (*s == '.') v = v << 8 | part, part = 0;
    else if (*s >= '0' && *s <= '9') part = part * 10 + uint32_t(*s - '0');
    else break;
  }
  return v << 8 | part;
}
constexpr uint32_t packVersion(const uint8_t v[3]) { return uint32_t(v[0]) << 16 | uint32_t(v[1]) << 8 | v[2]; }

// What this console is, for the rule.
struct Console {
  uint8_t arch = 0;                  // ARC_ARCH_*
  uint32_t os = 0;                   // packVersion of this Arclet OS
  uint16_t abi_major = ARC_ABI_MAJOR, abi_minor = ARC_ABI_MINOR;
  uint16_t (*interface)(uint16_t id) = nullptr;  // the version query() would give, 0 = none
  uint8_t panel = 0;                 // ARC_PANEL_*
  uint16_t width = 0, height = 0;    // panel pixels
  uint8_t formats = 0;               // bit (1 << ARC_CANVAS_*)
  uint16_t buttons = 0;              // ARC_BTN_* that can be pressed
  uint8_t axes = 0;
  bool pointer = false;
  uint32_t hardware = 0;             // ARC_HW_*
};

// What a package needs: its manifest plus the segment table, already read.
struct Needs {
  const ArcManifest *manifest = nullptr;
  const ArcSegment *segments = nullptr;
  uint32_t segment_count = 0;
};

struct Fit {
  ArcSegment segment = {};  // the one for this chip (arch 0 = none)
  Misfit misfit = Misfit::None;
  uint32_t detail = 0;      // the interface id, or the missing ARC_HW_* bits
  bool wasm = false;        // the package has a WASM server segment
};

// Does the manifest list this interface (required or optional)? What a module may call is
// what it listed: the kernel's services check this, never a guess from the code.
inline bool lists(const ArcManifest &m, uint16_t id) {
  for (uint32_t i = 0; i < m.interface_count && i < ARC_MANIFEST_INTERFACES; ++i)
    if ((m.interfaces[i].id & ~ARC_REQ_REQUIRED) == id) return true;
  return false;
}

inline bool needsInterface(const ArcManifest &m, uint16_t id) {
  for (uint32_t i = 0; i < m.interface_count && i < ARC_MANIFEST_INTERFACES; ++i)
    if (m.interfaces[i].id == (id | ARC_REQ_REQUIRED)) return true;
  return false;
}

inline bool actionAvailable(uint8_t action, const Console &c) {
  switch (action) {
    case ARC_ACTION_CONFIRM: return (c.buttons & ARC_BTN_A) || c.pointer;
    case ARC_ACTION_BACK: return c.buttons & ARC_BTN_B;
    case ARC_ACTION_MOVE: return (c.buttons & ARC_BTN_DPAD) == ARC_BTN_DPAD || c.axes >= 2 || c.pointer;
  }
  return false;
}

// The checks that need only the signed manifest (a catalog entry carries the same bytes):
// the OS, interfaces, display, input and hardware.
inline Fit fitManifest(const ArcManifest &m, const Console &c) {
  Fit f;
  if (packVersion(m.min_os) > c.os) {
    f.misfit = Misfit::System;
    return f;
  }
  for (uint32_t i = 0; i < m.interface_count; ++i) {
    const ArcRequirement &r = m.interfaces[i];
    if (!(r.id & ARC_REQ_REQUIRED)) continue;
    const uint16_t id = r.id & ~ARC_REQ_REQUIRED;
    const uint16_t have = c.interface ? c.interface(id) : 0;
    f.detail = id;
    if (!have) {
      f.misfit = Misfit::Interface;
      return f;
    }
    if (ARC_VERSION_MAJOR(have) != ARC_VERSION_MAJOR(r.version) ||
        ARC_VERSION_MINOR(have) < ARC_VERSION_MINOR(r.version)) {
      f.misfit = Misfit::InterfaceVersion;
      return f;
    }
  }
  f.detail = 0;
  if (!(m.panels & (1u << c.panel))) f.misfit = Misfit::Panel;
  else if (m.canvas_min_w > c.width || m.canvas_min_h > c.height || !(m.canvas_formats & c.formats))
    f.misfit = Misfit::Canvas;
  if (f.misfit != Misfit::None) return f;
  for (uint8_t a = 1; a; a <<= 1)
    if ((m.actions_required & a) && !actionAvailable(a, c)) f.misfit = Misfit::Input;
  if ((m.buttons_required & ~c.buttons) || m.axes_required > c.axes || (m.pointer == 2 && !c.pointer))
    f.misfit = Misfit::Input;
  if (f.misfit != Misfit::None) return f;
  if (m.hardware_required & ~c.hardware) {
    f.misfit = Misfit::Hardware;
    f.detail = m.hardware_required & ~c.hardware;
  }
  return f;
}

inline Fit fit(const Needs &n, const Console &c) {
  Fit f;
  const ArcManifest &m = *n.manifest;
  if (m.magic != ARC_MANIFEST_MAGIC || m.version != ARC_FORMAT_VERSION || m.size != sizeof(ArcManifest) ||
      m.interface_count > ARC_MANIFEST_INTERFACES) {
    f.misfit = Misfit::Format;
    return f;
  }
  bool major = false;
  const ArcSegment *mine = nullptr;
  for (uint32_t i = 0; i < n.segment_count; ++i) {
    const ArcSegment &s = n.segments[i];
    if (s.arch == ARC_ARCH_WASM) {
      f.wasm = true;
      continue;
    }
    if (s.abi_major == c.abi_major) major = true;
    if (s.arch == c.arch) mine = &s;
  }
  if (!major) f.misfit = Misfit::Abi;
  else if (!mine) f.misfit = Misfit::WrongArch;
  if (f.misfit != Misfit::None) return f;
  f.segment = *mine;
  if (mine->abi_major != c.abi_major || mine->abi_minor > c.abi_minor) {
    f.misfit = Misfit::AbiMinor;
    return f;
  }
  const Fit rest = fitManifest(m, c);
  f.misfit = rest.misfit;
  f.detail = rest.detail;
  return f;
}

// From a package's bytes: read(offset, out, len) -> bool; `limit` is where the signed bytes
// end. Reads the header's manifest and segment table, then applies the rule.
template <class Read>
Fit fitPackage(const ArcHeader &h, size_t limit, const Console &c, Read read, ArcManifest &m) {
  Fit f;
  auto in = [&](uint64_t off, uint64_t len) { return off <= limit && len <= limit - off; };
  if (h.magic != ARC_MAGIC || h.format_version != ARC_FORMAT_VERSION) {
    f.misfit = Misfit::Format;
    return f;
  }
  ArcSegment segments[4];
  if (h.segment_count == 0 || h.segment_count > 4 || h.manifest_size < sizeof(ArcManifest) ||
      !in(h.manifest_offset, sizeof m) || !in(h.segment_offset, uint64_t(h.segment_count) * sizeof(ArcSegment)) ||
      !read(h.manifest_offset, &m, sizeof m) ||
      !read(h.segment_offset, segments, h.segment_count * sizeof(ArcSegment))) {
    f.misfit = Misfit::Truncated;
    return f;
  }
  return fit(Needs{&m, segments, h.segment_count}, c);
}

}  // namespace arclet::loader
