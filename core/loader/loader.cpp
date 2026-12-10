#include "loader/loader.h"

#include <esp_heap_caps.h>
#include <string.h>

#include <arclet/arc_format.h>

#include "arc_keys.h"  // generated from keys/*.pub by sdk/tools/arckeys.py
#include "loader/ed25519_verify.h"
#include "loader/sha512.h"

#ifndef ARCLET_DEV_MODE
#define ARCLET_DEV_MODE 0  // release: only project-signed modules
#endif

namespace arclet::loader {

const char *errorName(Error e) {
  switch (e) {
    case Error::None: return "ok";
    case Error::BadHeader: return "bad header";
    case Error::AbiMismatch: return "ABI version mismatch";
    case Error::Truncated: return "truncated image";
    case Error::NoExecMemory: return "not enough IRAM for code";
    case Error::NoDataMemory: return "not enough DRAM for data";
    case Error::BadReloc: return "bad relocation";
    case Error::Unsigned: return "unsigned module (allowed only in developer mode)";
    case Error::BadSignature: return "signature does not match (damaged or modified)";
    case Error::UntrustedKey: return "signed with an unknown key";
    case Error::WrongDisplay: return "the game does not support this display";
    case Error::NoRamBudget: return "not enough memory for this game";
  }
  return "?";
}

namespace {
void sha512parts(const uint8_t *a, size_t an, const uint8_t *b, size_t bn, const uint8_t *c, size_t cn,
                 uint8_t out[64]) {
  Sha512 x;
  x.init(); x.update(a, an); x.update(b, bn); x.update(c, cn); x.final(out);
}
}  // namespace

Error verify(const uint8_t *image, size_t size, uint32_t display_modes, ArcMeta *meta_out, const char **signer) {
  *signer = nullptr;
  ArcHeader h;
  if (size < sizeof(h)) return Error::Truncated;
  memcpy(&h, image, sizeof(h));
  if (h.magic != ARC_MAGIC) return Error::BadHeader;
  const size_t body = sizeof(h) + size_t(h.text_size) + h.data_size + size_t(h.reloc_count) * 4;
  if (body > size) return Error::Truncated;

  size_t signed_len = size;
  ArcSignature sig;
  if (size >= body + sizeof(sig)) {
    memcpy(&sig, image + size - sizeof(sig), sizeof(sig));
    if (sig.magic == ARC_SIG_MAGIC) {
      signed_len = size - sizeof(sig);
      const TrustedKey *key = nullptr;
      for (int i = 0; i < kTrustedKeyCount; i++) {
        uint32_t id;
        memcpy(&id, kTrustedKeys[i].pub, 4);
        if (id == sig.key_id && (ARCLET_DEV_MODE || !kTrustedKeys[i].dev_only)) key = &kTrustedKeys[i];
      }
      if (!key) return Error::UntrustedKey;
      if (!ed25519::verify(key->pub, image, signed_len, sig.sig, sha512parts)) return Error::BadSignature;
      *signer = key->name;
    }
  }
  if (!*signer && !ARCLET_DEV_MODE) return Error::Unsigned;

  ArcMeta meta = {};
  if (signed_len >= body + sizeof(meta)) {
    memcpy(&meta, image + body, sizeof(meta));
    if (meta.magic != ARC_META_MAGIC || meta.format_version < 1) meta = ArcMeta{};
  }
  if (meta.magic) {
    meta.id[sizeof meta.id - 1] = meta.title_en[sizeof meta.title_en - 1] = 0;
    meta.title_uk[sizeof meta.title_uk - 1] = meta.author[sizeof meta.author - 1] = 0;
    if (!(meta.display_modes & display_modes)) return Error::WrongDisplay;
    const size_t need = size_t(h.data_size) + h.bss_size + meta.ram_budget;
    if (heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL) < need) return Error::NoRamBudget;
  }
  if (meta_out) *meta_out = meta;
  return Error::None;
}

Error load(const uint8_t *image, size_t size, Module &m, uint32_t display_modes) {
  m = Module{};
  if (const Error e = verify(image, size, display_modes, &m.meta, &m.signer); e != Error::None) return e;
  ArcHeader h;
  if (size < sizeof(h)) return Error::Truncated;
  memcpy(&h, image, sizeof(h));
  if (h.magic != ARC_MAGIC) return Error::BadHeader;
  // Same MAJOR, and the game may not need functions newer than this system has.
  if (h.abi_major != ARCLET_ABI_MAJOR || h.abi_minor > ARCLET_ABI_MINOR) return Error::AbiMismatch;
  if ((h.text_size & 3) || h.entry >= h.text_size) return Error::BadHeader;
  const size_t need = sizeof(h) + size_t(h.text_size) + h.data_size + size_t(h.reloc_count) * 4;
  if (need > size) return Error::Truncated;

  const uint8_t *src_text = image + sizeof(h);
  const uint8_t *src_data = src_text + h.text_size;
  const uint8_t *src_rel = src_data + h.data_size;

  m.text = static_cast<uint32_t *>(heap_caps_malloc(h.text_size, MALLOC_CAP_EXEC | MALLOC_CAP_32BIT));
  if (!m.text) return Error::NoExecMemory;
  m.data = static_cast<uint8_t *>(heap_caps_malloc(h.data_size + h.bss_size + 4, MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL));
  if (!m.data) { unload(m); return Error::NoDataMemory; }
  m.text_size = h.text_size;
  m.data_size = h.data_size;
  m.bss_size = h.bss_size;
  memcpy(m.name, h.name, sizeof(m.name));
  m.name[sizeof(m.name) - 1] = 0;

  // IRAM only takes 32-bit accesses: copy word by word.
  for (uint32_t i = 0; i < h.text_size / 4; i++) {
    uint32_t w;
    memcpy(&w, src_text + i * 4, 4);
    m.text[i] = w;
  }
  memcpy(m.data, src_data, h.data_size);
  memset(m.data + h.data_size, 0, h.bss_size);

  const uint32_t text_base = reinterpret_cast<uint32_t>(m.text);
  const uint32_t data_base = reinterpret_cast<uint32_t>(m.data);
  for (uint32_t i = 0; i < h.reloc_count; i++) {
    uint32_t r;
    memcpy(&r, src_rel + i * 4, 4);
    const uint32_t off = r & ARC_RELOC_OFFSET_MASK;
    const uint32_t base = (r & ARC_RELOC_TO_DATA) ? data_base : text_base;
    if (r & ARC_RELOC_IN_DATA) {
      if (off + 4 > h.data_size) { unload(m); return Error::BadReloc; }
      uint32_t v;
      memcpy(&v, m.data + off, 4);
      v += base;
      memcpy(m.data + off, &v, 4);
    } else {
      if ((off & 3) || off + 4 > h.text_size) { unload(m); return Error::BadReloc; }
      m.text[off / 4] += base;
    }
  }

  m.entry = reinterpret_cast<GameMainFn>(text_base + h.entry);
  return Error::None;
}

void unload(Module &m) {
  heap_caps_free(m.text);
  heap_caps_free(m.data);
  m = Module{};
}

}  // namespace arclet::loader
