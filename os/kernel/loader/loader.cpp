#include <arclet/files_abi.h>
#include "kernel/loader/loader.h"

#include <stdio.h>
#include <string.h>
#include <algorithm>

#include "arc_keys.h"  // generated from keys/*.pub by os/tools/arckeys.py
#include "hal/hal.h"
#include "kernel/loader/ed25519_verify.h"
#include "kernel/loader/sha512.h"

#ifndef ARCLET_DEV_MODE
#define ARCLET_DEV_MODE 0  // release: only project-signed modules
#endif

#ifndef ARCLET_VERSION
#define ARCLET_VERSION "0.0.0"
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
    case Error::NoDataBlock: return "no large enough contiguous DRAM block for game data";
    case Error::BadReloc: return "bad relocation";
    case Error::Unsigned: return "unsigned module (allowed only in developer mode)";
    case Error::BadSignature: return "signature does not match (damaged or modified)";
    case Error::UntrustedKey: return "signed with an unknown key";
    case Error::BadCert: return "publisher certificate is not valid";
    case Error::WrongDisplay: return "does not run on this screen";
    case Error::WrongArch: return "no code for this chip in the module";
    case Error::TestExpired: return "test expired or time unavailable";
    case Error::NeedsSystem: return "needs a newer Arclet OS";
    case Error::PreRelease: return "built for a pre-release Arclet ABI; rebuild it with SDK 0.2 or newer";
    case Error::NeedsInterface: return "needs an interface this system does not have";
    case Error::NeedsInput: return "needs controls this console does not have";
    case Error::NeedsHardware: return "needs hardware this console does not have";
  }
  return "?";
}

namespace {
constexpr uint32_t kSystemVersion = packVersion(ARCLET_VERSION);

Error misfitError(Misfit m) {
  switch (m) {
    case Misfit::None: return Error::None;
    case Misfit::Truncated: return Error::Truncated;
    case Misfit::Format: return Error::PreRelease;
    case Misfit::Abi:
    case Misfit::AbiMinor: return Error::AbiMismatch;
    case Misfit::WrongArch: return Error::WrongArch;
    case Misfit::System: return Error::NeedsSystem;
    case Misfit::Interface:
    case Misfit::InterfaceVersion: return Error::NeedsInterface;
    case Misfit::Panel:
    case Misfit::Canvas: return Error::WrongDisplay;
    case Misfit::Input: return Error::NeedsInput;
    case Misfit::Hardware: return Error::NeedsHardware;
  }
  return Error::BadHeader;
}

const char *interfaceName(uint32_t id) {
  static const char *const names[] = {"", "core", "display", "gfx", "text", "input", "audio", "saves", "memory",
                                      "resources", "net", "local", "online", "database", "files", "achievements",
                                      "r3d"};
  if (id < sizeof names / sizeof names[0]) return names[id];
  return id == ARC_IF_SYSTEM ? "system" : "unknown";
}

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

Error dataMemoryError(uint64_t bytes, const hal::MemInfo &mem) {
  return mem.data_free >= bytes && mem.data_largest < bytes ? Error::NoDataBlock : Error::NoDataMemory;
}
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

uint32_t systemVersion() { return kSystemVersion; }

void misfitText(const Fit &f, char *out, size_t size) {
  switch (f.misfit) {
    case Misfit::Interface:
      snprintf(out, size, "needs the %s interface, which this system does not have", interfaceName(f.detail));
      return;
    case Misfit::InterfaceVersion:
      snprintf(out, size, "needs a newer %s interface than this system has", interfaceName(f.detail));
      return;
    case Misfit::Hardware:
      snprintf(out, size, "needs hardware this console does not have (0x%x)", unsigned(f.detail));
      return;
    default:
      snprintf(out, size, "%s", errorName(misfitError(f.misfit)));
  }
}

Error checkSystem(const uint8_t *block, size_t size, uint32_t &permissions) {
  permissions = 0;
  ArcSystemManifest m;
  if (size < sizeof m) return Error::BadHeader;
  memcpy(&m, block, sizeof m);
  if (m.magic != ARC_SYSTEM_MANIFEST_MAGIC || m.size < sizeof m || m.size > size) return Error::BadHeader;
  // The oldest OS it runs on is the manifest's min_os, which fit() checks.
  if (m.permissions & ~uint32_t(ARC_PERM_ALL)) return Error::NeedsSystem;
  permissions = m.permissions;
  return Error::None;
}

bool systemTrusted(const Info &info) {
  if (!info.signer) return ARCLET_DEV_MODE;
  if (!info.cert_name[0]) return true;
  return !strcmp(info.cert_name, "system") || !strcmp(info.cert_name, "store");
}

template <class Read, class CheckSignature>
static Error verifyImage(Read read, CheckSignature checkSignature, size_t size, const Console &console,
                         bool check_ram, Info &info, bool pinnedTest=false, InstallSource source=InstallSource::Normal,
                         const uint8_t *localKey=nullptr) {
  const bool localUsbGame = source == InstallSource::LocalUsbGame, developer = source == InstallSource::Developer;
  info = Info{};
  ArcHeader h;
  if (size < sizeof(h) || !read(0, &h, sizeof(h))) return Error::Truncated;
  if (h.magic != ARC_MAGIC) return Error::BadHeader;
  if (h.format_version != ARC_FORMAT_VERSION) return Error::PreRelease;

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
      info.releasePublisher = !root->dev_only;
      snprintf(info.signer_buf, sizeof info.signer_buf, "%s (via %s)", cert.name, root->name);
      info.signer = info.signer_buf;
      signed_len -= sizeof(cert);
    } else {
      const TrustedKey *key = rootKey(sig.key_id);
      if (key) {
        if (!checkSignature(key->pub, signed_len, sig.sig)) return Error::BadSignature;
        info.signer = key->name;
      } else {
        // Never add the supplied key to rootKey() or accept its certificates.
        const bool known = localKey && !memcmp(localKey, &sig.key_id, sizeof sig.key_id);
        if (!developer && !(localUsbGame && known)) return Error::UntrustedKey;
        if (known && !checkSignature(localKey, signed_len, sig.sig)) return Error::BadSignature;
        info.signer = "dev";
      }
    }
  }
  if (!pinnedTest && !info.signer && !ARCLET_DEV_MODE && !localUsbGame && !developer) return Error::Unsigned;

  // ---- manifest
  ArcManifest &m = info.manifest;
  if (!in(h.manifest_offset, sizeof(ArcManifest), signed_len) || h.manifest_size < sizeof(ArcManifest))
    return Error::Truncated;
  if (!read(h.manifest_offset, &m, sizeof(m))) return Error::Truncated;
  if (m.magic != ARC_MANIFEST_MAGIC) return Error::BadHeader;
  if (m.version != ARC_FORMAT_VERSION || m.size != sizeof(ArcManifest)) return Error::PreRelease;
  m.id[sizeof m.id - 1] = m.title_en[sizeof m.title_en - 1] = 0;
  m.title_uk[sizeof m.title_uk - 1] = m.author[sizeof m.author - 1] = 0;

  if (m.kind > ARC_KIND_DRIVER) return Error::BadHeader;
  if (localUsbGame && m.kind != ARC_KIND_GAME) return Error::UntrustedKey;
  if (developer && m.kind == ARC_KIND_SYSTEM) return Error::UntrustedKey;
  if (m.kind != ARC_KIND_GAME) {  // system apps and drivers carry permissions and a minimum OS
    uint8_t block[sizeof(ArcSystemManifest) + 64];  // a driver's block follows (driver_pick.h)
    const size_t extra = h.manifest_size - sizeof(ArcManifest);
    const size_t n = extra < sizeof block ? extra : sizeof block;
    if (!in(h.manifest_offset, h.manifest_size, signed_len) ||
        (n && !read(h.manifest_offset + sizeof(ArcManifest), block, n))) return Error::Truncated;
    const Error e = checkSystem(block, extra, info.permissions);
    if (e != Error::None) return e;
    if (m.kind == ARC_KIND_DRIVER && !driverFacts(block, n, m.game_version, info.driver)) return Error::BadHeader;
  }

  // ---- the admission rule, the same as the library and the Store (fit.h)
  ArcManifest unterminated;
  info.fit = fitPackage(h, signed_len, console, read, unterminated);
  info.segment = info.fit.segment;
  if (const Error e = misfitError(info.fit.misfit); e != Error::None) return e;
  const ArcSegment &s = info.segment;
  const uint64_t body = uint64_t(s.text_size) + s.data_size + uint64_t(s.reloc_count) * 4;
  if (uint64_t(s.offset) + body > signed_len) return Error::Truncated;
  if (s.reserved[2] & ARC_SEGMENT_FLASH) {
    auto &f = info.flash;
    if (s.data_size < sizeof f || !read(size_t(s.offset) + s.text_size, &f, sizeof f) ||
        f.magic != ARC_FLASH_MAGIC || f.ram_offset > f.writable_offset || f.writable_offset > s.data_size ||
        f.ram_offset < sizeof f || f.resource_size > f.ram_offset - sizeof f ||
        f.resource_size > INT32_MAX || (f.ram_offset & 15) || (f.writable_offset & 7))
      return Error::BadHeader;
  }

  const uint64_t need = uint64_t(s.data_size - info.flash.ram_offset) + s.bss_size + 4;
  if (check_ram) {
    const auto mem = hal::memInfo();
    if (mem.data_largest < need) return dataMemoryError(need, mem);
  }
  return Error::None;
}

Error verify(const uint8_t *image, size_t size, const Console &console, Info &info) {
  auto read = [&](size_t offset, void *out, size_t len) {
    memcpy(out, image + offset, len);
    return true;
  };
  auto signature = [&](const uint8_t *pub, size_t len, const uint8_t *sig) {
    return ed25519::verify(pub, image, len, sig, sha512parts);
  };
  return verifyImage(read, signature, size, console, true, info);
}

Error verifyInstall(FILE *file, size_t size, const Console &console, Info &info, InstallSource source,
                    const uint8_t *localKey, InstallProgress progress, void *ctx) {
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
    const size_t total = len;
    while (len) {
      const size_t n = len < sizeof(chunk) ? len : sizeof(chunk);
      if (fread(chunk, 1, n, file) != n) return false;
      hash.update(chunk, n);
      len -= n;
      if (progress && (!len || (total - len) % (16u * 1024) == 0)) progress(ctx, total - len, total);
    }
    hash.final(digest);
    return ed25519::verifyChallenge(pub, sig, digest);
  };
  return verifyImage(read, signature, size, console, false, info, false, source, localKey);
}

template <class Read>
static Error loadSegment(Read read, Module &m) {
  const ArcSegment &s = m.info.segment;
  // fit() chose this segment: same ABI major, a minor this host has.
  if (s.abi_major != ARC_ABI_MAJOR || s.abi_minor > ARC_ABI_MINOR) return Error::AbiMismatch;
  if ((s.text_size & 3) || s.entry >= s.text_size) return Error::BadHeader;

  const size_t data_at = size_t(s.offset) + s.text_size;
  const size_t reloc_at = data_at + s.data_size;
  const uint32_t skip = m.info.flash.ram_offset;
  const uint32_t data_size = s.data_size - skip;
  if (uint64_t(data_size) + s.bss_size + 4 > SIZE_MAX) return Error::BadHeader;

  m.text = static_cast<uint32_t *>(hal::allocExec(s.text_size));
  if (!m.text) return Error::NoExecMemory;
  const size_t data_bytes = size_t(data_size) + s.bss_size + 4;
  m.data = static_cast<uint8_t *>(hal::allocData(data_bytes));
  if (!m.data) {
    const auto error = dataMemoryError(data_bytes, hal::memInfo());
    unload(m);
    return error;
  }
  m.text_size = s.text_size;
  m.data_size = data_size;
  m.bss_size = s.bss_size;
  memcpy(m.name, m.info.manifest.id, sizeof(m.name));
  m.name[sizeof(m.name) - 1] = 0;

  if (!read(data_at + skip, m.data, data_size)) { unload(m); return Error::Truncated; }
  memset(m.data + data_size, 0, s.bss_size);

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
    const bool to_data = r & ARC_RELOC_TO_DATA;
    const uint32_t base = to_data ? data_base - skip : text_base;
    if (r & ARC_RELOC_IN_DATA) {
      if (off < skip || off + 4 > s.data_size) { err = Error::BadReloc; break; }
      uint8_t *word = m.data + off - skip;
      uint32_t v;
      memcpy(&v, word, 4);
      if (skip && to_data && v < skip) { err = Error::BadReloc; break; }
      v += base;
      memcpy(word, &v, 4);
    } else {
      if ((off & 3) || off + 4 > s.text_size) { err = Error::BadReloc; break; }
      uint32_t *word = m.text + off / 4;
      const uint32_t offset = hal::readExecWord(word);
      if (skip && to_data && offset < skip) { err = Error::BadReloc; break; }
      const uint32_t value = offset + base;
      hal::writeExec(word, &value, sizeof(value));
    }
  }
  if (err != Error::None) { unload(m); return err; }

  m.entry = reinterpret_cast<ArcEntryFn>(text_base + s.entry);
  return Error::None;
}

Error load(const uint8_t *image, size_t size, Module &m, const Console &console) {
  m = Module{};
  if (const Error e = verify(image, size, console, m.info); e != Error::None) return e;
  if (m.info.flash.resource_size)
    m.resource_bytes = image + size_t(m.info.segment.offset) + m.info.segment.text_size + sizeof(ArcFlashLayout);
  return loadSegment([&](size_t at, void *dst, size_t n) {
    memcpy(dst, image + at, n);
    return true;
  }, m);
}

Error loadFile(FILE *file, size_t size, Module &m, const Console &console, InstallSource source) {
  m = Module{};
  if (const Error e = verifyInstall(file, size, console, m.info, source); e != Error::None) return e;
  return loadVerifiedFile(file, m);
}

Error loadVerifiedFile(FILE *file, Module &m) {
  const auto result = loadSegment([&](size_t at, void *dst, size_t n) {
    return fseek(file, long(at), SEEK_SET) == 0 && fread(dst, 1, n, file) == n;
  }, m);
  if (result == Error::None && m.info.flash.resource_size) m.resource_file = file;
  return result;
}

int32_t readResource(const Module &m, uint32_t offset, void *buf, uint32_t size) {
  const uint32_t available = m.info.flash.resource_size;
  if (offset >= available || !size) return 0;
  if (!buf) return -1;
  size = std::min(size, available - offset);
  if (m.resource_bytes) {
    memcpy(buf, m.resource_bytes + offset, size);
  } else {
    const auto &s = m.info.segment;
    const size_t at = size_t(s.offset) + s.text_size + sizeof(ArcFlashLayout) + offset;
    if (!m.resource_file || fseek(m.resource_file, long(at), SEEK_SET) ||
        fread(buf, 1, size, m.resource_file) != size) return -1;
  }
  return size;
}

// AT28 is deliberately not ArcSignature/ArcCert. This authority can only
// attest a single package hash for private execution, never a Store install.
Error TestGrant::authorize(std::string_view game, std::string_view pin, std::string_view permit,
                           uint64_t serverTime, uint64_t requestedUs, uint64_t nowUs, int64_t utc) {
  *this = TestGrant{};
#ifndef ARCLET_TEST_SIGNER_HEX
  (void)game; (void)pin; (void)permit; (void)serverTime; (void)requestedUs; (void)nowUs; (void)utc;
  return Error::UntrustedKey;
#else
  auto decode = [](std::string_view hex, uint8_t *dst, size_t n) {
    auto digit = [](char c) {
      return (c >= '0' && c <= '9') ? c-'0' : (c >= 'a' && c <= 'f') ? c-'a'+10 : -1;
    };
    if (hex.size() != 2 * n) return false;
    for (size_t i = 0; i < n; ++i) {
      const int hi = digit(hex[2*i]), lo = digit(hex[2*i+1]);
      if (hi < 0 || lo < 0) return false;
      dst[i] = uint8_t(hi*16 + lo);
    }
    return true;
  };
  uint8_t pub[32], wire[180];
  if (!decode(ARCLET_TEST_SIGNER_HEX, pub, sizeof pub)) return Error::UntrustedKey;
  if (!decode(permit, wire, sizeof wire) || memcmp(wire, "AT28", 4) ||
      !decode(pin, digest_, sizeof digest_) || memcmp(wire + 20, digest_, sizeof digest_) ||
      game.empty() || game.size() >= sizeof game_ ||
      game.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-_") != std::string_view::npos ||
      memcmp(wire + 84, game.data(), game.size())) return Error::BadSignature;
  for (size_t i = game.size(); i < 32; ++i)
    if (wire[84 + i]) return Error::BadSignature;
  if (!ed25519::verify(pub, wire, 116, wire + 116, sha512parts)) return Error::BadSignature;
  auto le64 = [](const uint8_t *p) {
    uint64_t v = 0;
    for (int i = 7; i >= 0; --i) v = (v << 8) | p[i];
    return v;
  };
  issued_ = le64(wire + 4);
  expires_ = le64(wire + 12);
  if (!issued_ || issued_ >= expires_ || expires_ - issued_ > 28u*86400 ||
      serverTime < issued_ || serverTime >= expires_) return Error::TestExpired;
  // TLS supplies fresh UTC, floored to seconds. Count from *before* the
  // request, rounding its timestamp up. Network delay, confirmation dialogs,
  // clock rollback and a long game must never extend the signed window.
  const uint64_t duration = (expires_ - serverTime - 1) * 1000000ULL;
  // Reserve the runner's 500 ms HOME grace and 100 ms of scheduling
  // headroom inside the window, not after it.
  constexpr uint64_t shutdownUs = 600000;
  if (duration <= shutdownUs || duration > UINT64_MAX - requestedUs) return Error::TestExpired;
  requestedUs_ = requestedUs;
  deadlineUs_ = requestedUs + duration - shutdownUs;
  if (!valid(nowUs, utc)) {
    deadlineUs_ = 0;
    return Error::TestExpired;
  }
  memcpy(game_, game.data(), game.size());
  return Error::None;
#endif
}

bool rememberInstalledGameServices(FILE *file, size_t size, Module &m, bool localDevelopment,
                                  const uint8_t *alreadyVerifiedDigest) {
  m.serviceLaunch = {};
  const auto &a = m.info.manifest;
  if (!file || !size || m.privateTest || a.kind != ARC_KIND_GAME ||
      !lists(a, ARC_IF_ONLINE))
    return false;
  using Origin = GameServiceLaunch::Origin;
  const std::string_view signer = m.info.signer ? m.info.signer : "";
  const std::string_view certificate = m.info.cert_name;
  const auto origin = m.info.releasePublisher && certificate == "store" ? Origin::Store :
      localDevelopment && certificate.empty() && (signer.empty() || signer == "dev") ?
          Origin::Development : Origin::None;
  if (origin == Origin::None) return false;
  GameServiceLaunch launch;
  if (alreadyVerifiedDigest) {
    memcpy(launch.digest,alreadyVerifiedDigest,sizeof launch.digest);
  } else {
    if (fseek(file,0,SEEK_SET)) return false;
    Sha512 hash;
    hash.init();
    uint8_t bytes[512];
    for (size_t left=size; left;) {
      const auto n=std::min(left,sizeof bytes);
      if (fread(bytes,1,n,file)!=n) return false;
      hash.update(bytes,n);
      left-=n;
    }
    hash.final(launch.digest);
  }
  launch.origin=origin;
  launch.version=a.game_version;
  memcpy(launch.game,a.id,sizeof launch.game);
  m.serviceLaunch=launch;
  return m.serviceLaunch.active();
}

Error loadTest(FILE *file, const TestGrant &grant, Module &m, const Console &console, uint64_t nowUs, int64_t utc, void (*beforeAcquireMemory)(const Module &)) {
  m=Module{};
  if (!grant.valid(nowUs, utc)) return Error::TestExpired;
  if (!file || fseek(file,0,SEEK_END)) return Error::BadSignature;
  long size=ftell(file);
  if (size<=0 || fseek(file,0,SEEK_SET)) return Error::Truncated;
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
  if (memcmp(grant.digest_, digest, sizeof digest)) return Error::BadSignature;
  auto read=[&](size_t at,void *dst,size_t n) {
    return fseek(file,long(at),SEEK_SET)==0 && fread(dst,1,n,file)==n;
  };
  auto reject=[](const uint8_t *,size_t,const uint8_t *){return false;};
  auto e=verifyImage(read,reject,size,console,true,m.info,true);
  if (e!=Error::None) return e;
  auto &a=m.info.manifest;
  if (a.kind!=ARC_KIND_GAME || strcmp(a.id,grant.game_)) return Error::BadHeader;
  m.cloudFeatures = a.permissions & (ARC_PERMIT_CLOUD_DATABASE | ARC_PERMIT_CLOUD_FILES);
  if (m.cloudFeatures) {
    memcpy(m.databaseGame,a.id,sizeof m.databaseGame);
    memcpy(m.databaseDigest,digest,sizeof m.databaseDigest);
  }
  if (lists(a, ARC_IF_ONLINE)) {
    m.serviceLaunch.origin=GameServiceLaunch::Origin::Testers;
    m.serviceLaunch.version=a.game_version;
    memcpy(m.serviceLaunch.game,a.id,sizeof m.serviceLaunch.game);
    memcpy(m.serviceLaunch.digest,digest,sizeof m.serviceLaunch.digest);
  }
  a.permissions &= ~(ARC_PERMIT_CLOUD_DATABASE | ARC_PERMIT_CLOUD_FILES);  // granted through m, not the id
  m.privateTest=true;
  m.testDeadlineUs=grant.deadlineUs_;
  memcpy(a.id, "test_", 5);
  for (unsigned i = 0; i < 10; ++i) {
    a.id[5 + 2*i] = hex[digest[i] >> 4];
    a.id[6 + 2*i] = hex[digest[i] & 15];
  }
  a.id[25] = 0;
  if (beforeAcquireMemory) beforeAcquireMemory(m);
  return loadVerifiedFile(file,m);
}

void unload(Module &m) {
  if (m.release_flash) m.release_flash();
  else if (m.text) hal::freeExec(m.text);
  if (m.data) hal::freeMem(m.data);
  m = Module{};
}

}  // namespace arclet::loader
