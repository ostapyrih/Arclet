#include "kernel/loader/loader.h"

#include <stdio.h>
#include <string.h>
#include <algorithm>

#include "arc_keys.h"  // generated from keys/*.pub by sdk/tools/arckeys.py
#include "hal/hal.h"
#include "kernel/loader/ed25519_verify.h"
#include "kernel/loader/sha512.h"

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
    case Error::NoExecMemory: return "not enough executable RAM for code";
    case Error::NoDataMemory: return "not enough DRAM for data";
    case Error::BadReloc: return "bad relocation";
    case Error::Unsigned: return "unsigned module (allowed only in developer mode)";
    case Error::BadSignature: return "signature does not match (damaged or modified)";
    case Error::UntrustedKey: return "signed with an unknown key";
    case Error::BadCert: return "publisher certificate is not valid";
    case Error::WrongDisplay: return "the game does not support this display";
    case Error::WrongArch: return "no code for this chip in the module";
  }
  return "?";
}

namespace {
void sha512parts(const uint8_t *a, size_t an, const uint8_t *b, size_t bn, const uint8_t *c, size_t cn,
                 uint8_t out[64]) {
  Sha512 x;
  x.init(); x.update(a, an); x.update(b, bn); x.update(c, cn); x.final(out);
}

const TrustedKey *rootKey(uint32_t id) {
  for (int i = 0; i < kTrustedKeyCount; i++) {
    uint32_t k;
    memcpy(&k, kTrustedKeys[i].pub, 4);
    if (k == id && (ARCLET_DEV_MODE || !kTrustedKeys[i].dev_only)) return &kTrustedKeys[i];
  }
  return nullptr;
}

bool in(size_t off, size_t len, size_t size) { return off <= size && len <= size - off; }
}  // namespace

Error verifyDetached(const uint8_t *msg, size_t len, const uint8_t *sig_bytes, size_t sig_len, const char **signer,
                     const char *cert_name) {
  ArcSignature sig;
  ArcCert cert;
  const bool has_cert = sig_len == sizeof(cert) + sizeof(sig);
  if (sig_len != sizeof(sig) && !has_cert) return Error::Unsigned;
  memcpy(&sig, sig_bytes + sig_len - sizeof(sig), sizeof(sig));
  if (sig.magic != ARC_SIG_MAGIC) return Error::Unsigned;
  if (has_cert) {  // a key vouched for by a root, allowed only under the expected name
    memcpy(&cert, sig_bytes, sizeof(cert));
    cert.name[sizeof cert.name - 1] = 0;
    if (cert.magic != ARC_CERT_MAGIC || !cert_name || strcmp(cert.name, cert_name) != 0) return Error::BadCert;
    const TrustedKey *root = rootKey(cert.root_key_id);
    if (!root) return Error::UntrustedKey;
    if (!ed25519::verify(root->pub, reinterpret_cast<const uint8_t *>(&cert), 64, cert.sig, sha512parts))
      return Error::BadCert;
    uint32_t pid;
    memcpy(&pid, cert.pub, 4);
    if (pid != sig.key_id) return Error::UntrustedKey;
    if (!ed25519::verify(cert.pub, msg, len, sig.sig, sha512parts)) return Error::BadSignature;
    if (signer) *signer = root->name;
    return Error::None;
  }
  const TrustedKey *key = rootKey(sig.key_id);
  if (!key) return Error::UntrustedKey;
  if (!ed25519::verify(key->pub, msg, len, sig.sig, sha512parts)) return Error::BadSignature;
  if (signer) *signer = key->name;
  return Error::None;
}

bool hasManifest(const ArcHeader &h, size_t size) {
  return h.magic == ARC_MAGIC && h.format_version == ARC_FORMAT_VERSION && in(h.manifest_offset, sizeof(ArcManifest), size);
}

bool checkManifest(ArcManifest &m) {
  if (m.magic != ARC_MANIFEST_MAGIC) return false;
  m.id[sizeof m.id - 1] = m.title_en[sizeof m.title_en - 1] = 0;
  m.title_uk[sizeof m.title_uk - 1] = m.author[sizeof m.author - 1] = 0;
  return true;
}

bool peek(const uint8_t *image, size_t size, ArcManifest &m) {
  ArcHeader h;
  if (size < sizeof(h)) return false;
  memcpy(&h, image, sizeof(h));
  if (!hasManifest(h, size)) return false;
  memcpy(&m, image + h.manifest_offset, sizeof(m));
  return checkManifest(m);
}

bool systemTrusted(const Info &info) {
  if (!info.signer) return ARCLET_DEV_MODE;
  if (!info.cert_name[0]) return true;
  return !strcmp(info.cert_name, "system") || !strcmp(info.cert_name, "store");
}

template <class Read, class CheckSignature>
static Error verifyImage(Read read, CheckSignature checkSignature, size_t size, uint32_t display_modes,
                         bool check_ram, Info &info, bool pinnedTest=false) {
  info = Info{};
  ArcHeader h;
  if (size < sizeof(h) || !read(0, &h, sizeof(h))) return Error::Truncated;
  if (h.magic != ARC_MAGIC || h.format_version != ARC_FORMAT_VERSION) return Error::BadHeader;

  // ---- signature (and an optional publisher certificate right before it)
  size_t signed_len = size;
  ArcSignature sig;
  if (size >= sizeof(h) + sizeof(sig) && !read(size - sizeof(sig), &sig, sizeof(sig))) return Error::Truncated;
  if (!pinnedTest && size >= sizeof(h) + sizeof(sig) && sig.magic == ARC_SIG_MAGIC) {
    signed_len = size - sizeof(sig);
    ArcCert cert;
    if (signed_len >= sizeof(cert) && !read(signed_len - sizeof(cert), &cert, sizeof(cert))) return Error::Truncated;
    const bool has_cert = signed_len >= sizeof(cert) && cert.magic == ARC_CERT_MAGIC;
    if (has_cert) {
      const TrustedKey *root = rootKey(cert.root_key_id);
      if (!root) return Error::UntrustedKey;
      if (!ed25519::verify(root->pub, reinterpret_cast<const uint8_t *>(&cert), 64, cert.sig, sha512parts))
        return Error::BadCert;
      uint32_t pid;
      memcpy(&pid, cert.pub, 4);
      if (pid != sig.key_id) return Error::UntrustedKey;
      if (!checkSignature(cert.pub, signed_len, sig.sig)) return Error::BadSignature;
      cert.name[sizeof cert.name - 1] = 0;
      memcpy(info.cert_name, cert.name, sizeof info.cert_name);
      snprintf(info.signer_buf, sizeof info.signer_buf, "%s (via %s)", cert.name, root->name);
      info.signer = info.signer_buf;
      signed_len -= sizeof(cert);
    } else {
      const TrustedKey *key = rootKey(sig.key_id);
      if (!key) return Error::UntrustedKey;
      if (!checkSignature(key->pub, signed_len, sig.sig)) return Error::BadSignature;
      info.signer = key->name;
    }
  }
  if (!pinnedTest && !info.signer && !ARCLET_DEV_MODE) return Error::Unsigned;

  // ---- manifest
  ArcManifest &m = info.manifest;
  if (!in(h.manifest_offset, sizeof(ArcManifest), signed_len) || h.manifest_size < sizeof(ArcManifest))
    return Error::Truncated;
  if (!read(h.manifest_offset, &m, sizeof(m))) return Error::Truncated;
  if (m.magic != ARC_MANIFEST_MAGIC) return Error::BadHeader;
  m.id[sizeof m.id - 1] = m.title_en[sizeof m.title_en - 1] = 0;
  m.title_uk[sizeof m.title_uk - 1] = m.author[sizeof m.author - 1] = 0;

  // ---- the code segment for this chip
  if (h.segment_count > 8 || !in(h.segment_offset, h.segment_count * sizeof(ArcSegment), signed_len))
    return Error::Truncated;
  for (uint32_t i = 0; i < h.segment_count; i++) {
    ArcSegment s;
    if (!read(h.segment_offset + i * sizeof(s), &s, sizeof(s))) return Error::Truncated;
    if (s.arch == hal::arch()) info.segment = s;
  }
  const ArcSegment &s = info.segment;
  if (!s.arch) return Error::WrongArch;
  const uint64_t body = uint64_t(s.text_size) + s.data_size + uint64_t(s.reloc_count) * 4;
  if (uint64_t(s.offset) + body > signed_len) return Error::Truncated;

  if (!(m.display_modes & display_modes)) return Error::WrongDisplay;
  const uint64_t need = uint64_t(s.data_size) + s.bss_size + 4;
  if (check_ram && hal::memInfo().data_largest < need) return Error::NoDataMemory;
  return Error::None;
}

Error verify(const uint8_t *image, size_t size, uint32_t display_modes, Info &info) {
  auto read = [&](size_t offset, void *out, size_t len) {
    memcpy(out, image + offset, len);
    return true;
  };
  auto signature = [&](const uint8_t *pub, size_t len, const uint8_t *sig) {
    return ed25519::verify(pub, image, len, sig, sha512parts);
  };
  return verifyImage(read, signature, size, display_modes, true, info);
}

Error verifyInstall(FILE *file, size_t size, uint32_t display_modes, Info &info) {
  auto read = [&](size_t offset, void *out, size_t len) {
    return fseek(file, long(offset), SEEK_SET) == 0 && fread(out, 1, len, file) == len;
  };
  auto signature = [&](const uint8_t *pub, size_t len, const uint8_t *sig) {
    if (fseek(file, 0, SEEK_SET) != 0) return false;
    Sha512 hash;
    hash.init();
    hash.update(sig, 32);
    hash.update(pub, 32);
    uint8_t chunk[512], digest[64];
    while (len) {
      const size_t n = len < sizeof(chunk) ? len : sizeof(chunk);
      if (fread(chunk, 1, n, file) != n) return false;
      hash.update(chunk, n);
      len -= n;
    }
    hash.final(digest);
    return ed25519::verifyChallenge(pub, sig, digest);
  };
  return verifyImage(read, signature, size, display_modes, false, info);
}

template <class Read>
static Error loadSegment(Read read, Module &m) {
  const ArcSegment &s = m.info.segment;
  // Pre-release: only modules built against exactly this ABI (rules start at 1.0).
  if (s.abi_major != ARCLET_ABI_MAJOR || s.abi_minor != ARCLET_ABI_MINOR) return Error::AbiMismatch;
  if ((s.text_size & 3) || s.entry >= s.text_size) return Error::BadHeader;

  const size_t data_at = size_t(s.offset) + s.text_size;
  const size_t reloc_at = data_at + s.data_size;
  if (uint64_t(s.data_size) + s.bss_size + 4 > SIZE_MAX) return Error::BadHeader;

  m.text = static_cast<uint32_t *>(hal::allocExec(s.text_size));
  if (!m.text) return Error::NoExecMemory;
  m.data = static_cast<uint8_t *>(hal::allocData(s.data_size + s.bss_size + 4));
  if (!m.data) { unload(m); return Error::NoDataMemory; }
  m.text_size = s.text_size;
  m.data_size = s.data_size;
  m.bss_size = s.bss_size;
  memcpy(m.name, m.info.manifest.id, sizeof(m.name));
  m.name[sizeof(m.name) - 1] = 0;

  if (!read(data_at, m.data, s.data_size)) { unload(m); return Error::Truncated; }
  memset(m.data + s.data_size, 0, s.bss_size);

  uint32_t chunk[128];
  for (size_t pos = 0; pos < s.text_size;) {
    const size_t n = std::min<size_t>(sizeof(chunk), s.text_size - pos);
    if (!read(s.offset + pos, chunk, n)) { unload(m); return Error::Truncated; }
    hal::writeExec(m.text + pos / 4, chunk, n);
    pos += n;
  }
  const uint32_t text_base = reinterpret_cast<uintptr_t>(m.text);
  const uint32_t data_base = reinterpret_cast<uintptr_t>(m.data);
  Error err = Error::None;
  for (uint32_t i = 0; i < s.reloc_count && err == Error::None; i++) {
    constexpr size_t count = sizeof(chunk) / sizeof(chunk[0]);
    if (i % count == 0 && !read(reloc_at + size_t(i) * 4, chunk,
                                std::min<size_t>(s.reloc_count - i, count) * 4)) {
      err = Error::Truncated;
      break;
    }
    const uint32_t r = chunk[i % count];
    const uint32_t off = r & ARC_RELOC_OFFSET_MASK;
    const uint32_t base = (r & ARC_RELOC_TO_DATA) ? data_base : text_base;
    if (r & ARC_RELOC_IN_DATA) {
      if (off + 4 > s.data_size) { err = Error::BadReloc; break; }
      uint32_t v;
      memcpy(&v, m.data + off, 4);
      v += base;
      memcpy(m.data + off, &v, 4);
    } else {
      if ((off & 3) || off + 4 > s.text_size) { err = Error::BadReloc; break; }
      uint32_t *word = m.text + off / 4;
      const uint32_t value = hal::readExecWord(word) + base;
      hal::writeExec(word, &value, sizeof(value));
    }
  }
  if (err != Error::None) { unload(m); return err; }

  m.entry = reinterpret_cast<GameMainFn>(text_base + s.entry);
  return Error::None;
}

Error load(const uint8_t *image, size_t size, Module &m, uint32_t display_modes) {
  m = Module{};
  if (const Error e = verify(image, size, display_modes, m.info); e != Error::None) return e;
  return loadSegment([&](size_t at, void *dst, size_t n) {
    memcpy(dst, image + at, n);
    return true;
  }, m);
}

Error loadFile(FILE *file, size_t size, Module &m, uint32_t display_modes) {
  m = Module{};
  if (const Error e = verifyInstall(file, size, display_modes, m.info); e != Error::None) return e;
  return loadSegment([&](size_t at, void *dst, size_t n) {
    return fseek(file, long(at), SEEK_SET) == 0 && fread(dst, 1, n, file) == n;
  }, m);
}

// Single-use private test. The pin comes from the authenticated owner queue,
// never from the file or its trailer. No installed-file entry point uses this path.
Error loadTest(FILE *file, const char *game, const char *pin, Module &m, uint32_t modes) {
  m=Module{};
  if (!file || strlen(pin)!=128 || fseek(file,0,SEEK_END)) return Error::BadSignature;
  long size=ftell(file);
  if (size<=0 || size>2097152 || fseek(file,0,SEEK_SET)) return Error::Truncated;
  Sha512 hash;
  hash.init();
  uint8_t bytes[512], digest[64];
  for (long left=size; left>0;) {
    size_t n=std::min<long>(left,sizeof bytes);
    if (fread(bytes,1,n,file)!=n) return Error::Truncated;
    hash.update(bytes,n);
    left-=n;
  }
  hash.final(digest);
  const char *hex="0123456789abcdef";
  for (unsigned i=0;i<64;i++)
    if (pin[2*i]!=hex[digest[i]>>4] || pin[2*i+1]!=hex[digest[i]&15]) return Error::BadSignature;
  auto read=[&](size_t at,void *dst,size_t n) {
    return fseek(file,long(at),SEEK_SET)==0 && fread(dst,1,n,file)==n;
  };
  auto reject=[](const uint8_t *,size_t,const uint8_t *){return false;};
  auto e=verifyImage(read,reject,size,modes,true,m.info,true);
  if (e!=Error::None) return e;
  auto &a=m.info.manifest;
  if (a.kind!=ARC_KIND_GAME || strcmp(a.id,game)) return Error::BadHeader;
  a.uses=a.needs=0;
  m.privateTest=true;
  snprintf(a.id,sizeof a.id,"test_%.20s",pin);
  return loadSegment(read,m);
}

void unload(Module &m) {
  if (m.text) hal::freeExec(m.text);
  if (m.data) hal::freeMem(m.data);
  m = Module{};
}

}  // namespace arclet::loader
