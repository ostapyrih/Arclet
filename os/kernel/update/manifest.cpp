#include "kernel/update/manifest.h"

#include <stdio.h>

#include "kernel/json.h"
#include "kernel/loader/loader.h"

namespace arclet::update {

const char *checkName(Check c) {
  switch (c) {
    case Check::Ok: return "ok";
    case Check::Unsigned: return "manifest is not signed";
    case Check::UntrustedKey: return "manifest signed with an unknown key";
    case Check::BadSignature: return "manifest signature does not match";
    case Check::BadManifest: return "manifest is malformed";
    case Check::NoImage: return "no firmware for this board in the release";
    case Check::WrongPartitions: return "firmware needs another flash layout (flash it over USB)";
    case Check::NotNewer: return "already up to date";
  }
  return "?";
}

uint32_t parseVersion(const std::string &s) {
  unsigned a, b, c;
  char tail;
  if (sscanf(s.c_str(), "%u.%u.%u%c", &a, &b, &c, &tail) != 3 || a > 255 || b > 255 || c > 255) return 0;
  return a << 16 | b << 8 | c;
}

std::string versionText(uint32_t v) {
  char b[16];
  snprintf(b, sizeof b, "%u.%u.%u", unsigned(v >> 16 & 0xFF), unsigned(v >> 8 & 0xFF), unsigned(v & 0xFF));
  return b;
}

std::string resolveUrl(const std::string &base, const std::string &url) {
  if (url.find("://") != std::string::npos) return url;
  const size_t slash = base.rfind('/');
  return (slash == std::string::npos ? std::string() : base.substr(0, slash + 1)) + url;
}

static bool hex(const std::string &s, uint8_t *out, size_t n) {
  if (s.size() != n * 2) return false;
  for (size_t i = 0; i < n; i++) {
    unsigned v;
    if (sscanf(s.c_str() + i * 2, "%2x", &v) != 1) return false;
    out[i] = uint8_t(v);
  }
  return true;
}

Check checkManifest(const std::string &text, const std::vector<uint8_t> &sig, const std::string &manifest_url,
                    const char *board, const char *partitions, uint32_t current_version, Release &out) {
  out = Release{};
  const char *signer = nullptr;
  switch (loader::verifyDetached(reinterpret_cast<const uint8_t *>(text.data()), text.size(), sig.data(), sig.size(),
                                 &signer, "system")) {
    case loader::Error::None: break;
    case loader::Error::UntrustedKey:
    case loader::Error::BadCert: return Check::UntrustedKey;  // not a "system" key the project vouched for
    case loader::Error::BadSignature: return Check::BadSignature;
    default: return Check::Unsigned;
  }
  out.signer = signer;

  json::Value m;
  if (!json::parse(text, m) || m["format"].asNumber(-1) != 0) return Check::BadManifest;
  out.version_text = m["version"].asString();
  out.version = parseVersion(out.version_text);
  if (!out.version) return Check::BadManifest;
  out.date = m["date"].asString();
  out.abi = m["abi"].asString();
  out.changes_en = m["changes"]["en"].asString();
  out.changes_uk = m["changes"]["uk"].asString(out.changes_en.c_str());

  const json::Value &img = m["images"][board];
  if (img.isNull()) return Check::NoImage;
  if (img["url"].asString().empty() || img["size"].asNumber() <= 0 || !hex(img["sha512"].asString(), out.sha512, 64))
    return Check::BadManifest;
  out.url = resolveUrl(manifest_url, img["url"].asString());
  out.size = uint32_t(img["size"].asNumber());
  if (img["partitions"].asString() != partitions) return Check::WrongPartitions;
  if (out.version <= current_version) return Check::NotNewer;
  return Check::Ok;
}

}  // namespace arclet::update
