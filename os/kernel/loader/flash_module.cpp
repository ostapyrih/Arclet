#include "kernel/loader/flash_module.h"
#include <algorithm>
#include <cstring>
#include <memory>
#include <new>
#include "hal/hal.h"
#include "hal/ota.h"

namespace arclet::loader {
namespace {
constexpr uint32_t page = 65536, sector = 4096;
bool readAt(FILE *f, uint32_t off, void *buf, size_t n) {
  return fseek(f, long(off), SEEK_SET) == 0 && fread(buf, 1, n, f) == n;
}
}

Error loadJavaRuntime(FILE *f, uint32_t size, uint32_t modes, uint32_t occupied, Module &m) {
  Error error = verifyInstall(f, size, modes, m.info);
  if (error != Error::None) return error;
  if (!m.info.signer || !systemTrusted(m.info) || m.info.manifest.kind != ARC_KIND_SYSTEM ||
      strcmp(m.info.manifest.id, "j2me")) return Error::UntrustedKey;
  const ArcSegment &s = m.info.segment;
  if (s.abi_minor != ARCLET_ABI_MINOR || s.abi_major != ARCLET_ABI_MAJOR) return Error::AbiMismatch;
  if (!s.text_size || s.entry >= s.text_size || (s.entry & 3) || (s.text_size & 3) ||
      uint64_t(s.offset) + s.text_size + s.data_size + uint64_t(s.reloc_count) * 4 > size) return Error::BadHeader;
  uint32_t header[2];
  if (s.data_size < sizeof header || !readAt(f, s.offset + s.text_size, header, sizeof header) ||
      header[0] != 0x31504958 || header[1] < sizeof header || header[1] > s.data_size || (header[1] & 7))
    return Error::BadHeader;
  const uint32_t ro = header[1], rw = s.data_size - ro;
  const uint32_t slot = hal::ota::slotSize();
  if (s.text_size > slot || ro > slot) return Error::Truncated;
  const uint32_t roPages = (ro + page - 1) / page, codePages = (s.text_size + page - 1) / page;
  if (roPages + codePages > slot / page) return Error::Truncated;
  const uint32_t roAt = (slot / page - roPages) * page, codeAt = roAt - codePages * page;
  if (occupied > codeAt) return Error::Truncated;
  const void *code = hal::ota::spareMapRuntime(codeAt, s.text_size, true);
  const void *constants = hal::ota::spareMapRuntime(roAt, ro, false);
  if (!code || !constants) return Error::NoExecMemory;
  if (uint64_t(rw) + s.bss_size > hal::memInfo().data_largest) return Error::NoDataMemory;
  std::unique_ptr<uint8_t, decltype(&hal::freeMem)> data(
      static_cast<uint8_t *>(hal::allocData(rw + s.bss_size)), hal::freeMem);
  std::unique_ptr<uint8_t[]> scratch(new (std::nothrow) uint8_t[sector]);
  if (!data || !scratch) return Error::NoDataMemory;
  memset(data.get() + rw, 0, s.bss_size);
  // Relocations in .arc are sorted by location flags, not by offset alone.
  // Read them once, then apply them by destination word, one flash sector at a time.
  constexpr uint32_t mask = ARC_RELOC_OFFSET_MASK;
  std::unique_ptr<uint32_t[]> reloc(new (std::nothrow) uint32_t[s.reloc_count]);
  if (!reloc) return Error::NoDataMemory;
  if (!readAt(f, s.offset + s.text_size + s.data_size, reloc.get(), s.reloc_count * 4)) return Error::Truncated;
  auto location = [](uint32_t r) { return r & ~uint32_t(ARC_RELOC_TO_DATA); };
  auto it = reloc.get();
  const auto end = it + s.reloc_count;
  std::sort(it, end, [&](uint32_t a, uint32_t b) { return location(a) < location(b); });
  auto copy = [&](bool isData, uint32_t start, uint32_t len, uint32_t destination, bool flash) {
    for (uint32_t n = 0; n < len;) {
      const uint32_t off = start + n, bytes = std::min(sector, len - n);
      uint8_t *p = flash ? scratch.get() : data.get() + n;
      if (flash) memset(p, 0xff, sector);
      if (!readAt(f, s.offset + (isData ? s.text_size : 0) + off, p, bytes)) return Error::Truncated;
      while (it != end && bool(*it & ARC_RELOC_IN_DATA) == isData && (*it & mask) < off + bytes) {
        uint32_t r = *it++, pos = r & mask, v;
        if (pos < off || (pos & 3) || off + bytes - pos < 4) return Error::BadReloc;
        memcpy(&v, p + pos - off, 4);
        if (r & ARC_RELOC_TO_DATA) {
          if (v > s.data_size + uint64_t(s.bss_size)) return Error::BadReloc;
          v = v < ro ? uintptr_t(constants) + v : uintptr_t(data.get()) + (v - ro);
        } else {
          if (v > s.text_size) return Error::BadReloc;
          v += uintptr_t(code);
        }
        memcpy(p + pos - off, &v, 4);
      }
      if (flash && !hal::ota::spareReplaceSector(destination + n, p)) return Error::Truncated;
      n += bytes;
    }
    return Error::None;
  };
  if ((error = copy(false, 0, s.text_size, codeAt, true)) != Error::None ||
      (error = copy(true, 0, ro, roAt, true)) != Error::None ||
      (error = copy(true, ro, rw, 0, false)) != Error::None) return error;
  if (it != end) return Error::BadReloc;
#if defined(ARCLET_STUDIO_QEMU) && defined(CONFIG_IDF_TARGET_ESP32S3)
  // The S3 emulator can keep the pre-write contents of a mapped flash page.
  // Reinstall the mappings and check that the relocated addresses still match.
  hal::ota::spareUnmapRuntime();
  if (hal::ota::spareMapRuntime(codeAt, s.text_size, true) != code ||
      hal::ota::spareMapRuntime(roAt, ro, false) != constants) return Error::NoExecMemory;
#endif
  m.data = data.release();
  m.entry = reinterpret_cast<GameMainFn>(uintptr_t(code) + s.entry);
  return Error::None;
}
}
