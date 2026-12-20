#include <arclet/files_abi.h>
#include "kernel/store/catalog.h"

#include <stdlib.h>
#include <string.h>

#include <arclet/system_api.h>

#include "kernel/json.h"
#include <arclet/abi.h>
#include "kernel/loader/fit.h"
#include "kernel/loader/loader.h"
#include "kernel/update/manifest.h"

namespace arclet::store {

namespace {
bool hex(const std::string &s, uint8_t *out, size_t n) {
  if (s.size() != n * 2) return false;
  for (size_t i = 0; i < n; i++) {
    int v = 0;
    for (int k = 0; k < 2; k++) {
      const char c = s[i * 2 + k];
      v <<= 4;
      if (c >= '0' && c <= '9') v |= c - '0';
      else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
      else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10;
      else return false;
    }
    out[i] = uint8_t(v);
  }
  return true;
}

struct Name {
  const char *name;
  uint32_t bits;
};
const Name kArchs[] = {{"esp32", 1u << ARC_ARCH_XTENSA_ESP32}, {"esp32s3", 1u << ARC_ARCH_XTENSA_ESP32S3},
                       {"riscv32", 1u << ARC_ARCH_RISCV32}};
const Name kHardware[] = {{"color-display", ARC_HW_COLOR_DISPLAY}, {"mono-display", ARC_HW_MONO_DISPLAY},
                          {"psram", ARC_HW_PSRAM}, {"sd", ARC_HW_SD}, {"speaker", ARC_HW_SPEAKER},
                          {"piezo", ARC_HW_PIEZO}, {"wifi", ARC_HW_WIFI}, {"gamepad", ARC_HW_GAMEPAD}};
const Name kProvides[] = {{"render3d", ARC_DRIVER_RENDER3D}};

// A list of names -> bits. An unknown name makes the entry unusable (ok = false):
// a requirement this console does not even know about cannot be met.
template <size_t N>
uint32_t bits(const json::Value &v, const Name (&table)[N], bool &ok) {
  uint32_t out = 0;
  if (v.isNull()) return 0;
  if (v.kind != json::Value::Array) return ok = false, 0;
  for (auto &item : v.items) {
    bool found = false;
    for (auto &n : table)
      if (item.asString() == n.name) out |= n.bits, found = true;
    ok &= found;
  }
  return out;
}

int nibble(char c) {
  return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

// The signed manifest the publisher copied from the package, as lowercase hex.
bool manifestHex(const std::string &hex, ArcManifest &m) {
  if (hex.size() != 2 * sizeof m) return false;
  auto *out = reinterpret_cast<uint8_t *>(&m);
  for (size_t i = 0; i < sizeof m; ++i) {
    const int hi = nibble(hex[2 * i]), lo = nibble(hex[2 * i + 1]);
    if (hi < 0 || lo < 0) return false;
    out[i] = uint8_t(hi << 4 | lo);
  }
  m.id[sizeof m.id - 1] = m.title_en[sizeof m.title_en - 1] = m.title_uk[sizeof m.title_uk - 1] = 0;
  m.author[sizeof m.author - 1] = m.net_hosts[sizeof m.net_hosts - 1] = 0;
  return m.magic == ARC_MANIFEST_MAGIC && m.version == ARC_FORMAT_VERSION && m.size == sizeof m &&
         m.interface_count <= ARC_MANIFEST_INTERFACES;
}

bool safeId(const std::string &id) {  // it becomes a file name
  for (char c : id)
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
  return true;
}

bool boundedInt(const json::Value &value, uint32_t min, uint32_t max, uint32_t &out) {
  const double n = value.asNumber(-1);
  if (!(n >= double(min) && n <= double(max)) || n != double(uint32_t(n))) return false;
  out = uint32_t(n);
  return true;
}

bool entry(const json::Value &g, const std::string &base, uint8_t arch, Entry &e, bool summary = false,
           uint32_t gameMax = kSmallPackageMax) {
  e.id = g["id"].asString();
  if (e.id.empty() || e.id.size() >= sizeof(ArcManifest{}.id) || !safeId(e.id)) return false;
  e.version_text = g["version"].asString();
  e.version = update::parseVersion(e.version_text);
  e.name_en = g["name"]["en"].asString(e.id.c_str());
  e.name_uk = g["name"]["uk"].asString(e.name_en.c_str());
  e.desc_en = g["description"]["en"].asString();
  e.desc_uk = g["description"]["uk"].asString(e.desc_en.c_str());
  e.author = g["author"].asString();
  e.genre = g["genre"].asString();
  e.license = g["license"].asString();
  e.source_url = g["source_url"].asString();
  e.icon_base64 = g["icon_base64"].asString();
  const std::string abi = g["abi"].asString();
  const size_t dot = abi.find('.');
  if (dot == std::string::npos) return false;
  e.abi_major = uint16_t(atoi(abi.c_str()));
  e.abi_minor = uint16_t(atoi(abi.c_str() + dot + 1));
  bool ok = true;
  e.archs = bits(g["arch"], kArchs, ok);
  ok &= manifestHex(g["manifest"].asString(), e.manifest) && e.manifest.game_version == e.version &&
        e.id == e.manifest.id;
  e.system = g["kind"].asString() == "system";
  e.driver = g["kind"].asString() == "driver";
  const uint8_t expectedKind = e.system ? ARC_KIND_SYSTEM : e.driver ? ARC_KIND_DRIVER : ARC_KIND_GAME;
  ok &= e.manifest.kind == expectedKind;
  const uint32_t max = expectedKind == ARC_KIND_GAME ? gameMax : kSmallPackageMax;
  if (e.driver) {  // an unknown interface or hardware name: a driver for a newer OS, skipped
    const json::Value &d = g["driver"];
    for (const auto &p : kProvides)
      if (d["provides"].asString() == p.name) e.facts.provides = uint8_t(p.bits);
    const double version = d["version"].asNumber(0), priority = d["priority"].asNumber(0);
    ok &= e.facts.provides && version >= 1 && version <= 255 && priority >= 0 && priority <= 65535;
    e.facts.version = uint8_t(version);
    e.facts.priority = uint16_t(priority);
    e.facts.hardware = bits(d["hardware"], kHardware, ok);
    e.facts.game_version = e.version;
  }
  if (!ok || !e.version || !e.archs) return false;
  if (summary) return boundedInt(g["size"], 1, max, e.size);
  const json::Value *download = &g;
  for (const auto &a : kArchs)
    if (a.bits == (1u << arch) && !g["downloads"][a.name].isNull()) download = &g["downloads"][a.name];
  e.url = update::resolveUrl(base, (*download)["url"].asString());
  return !(*download)["url"].asString().empty() && boundedInt((*download)["size"], 1, max, e.size) &&
         hex((*download)["sha512"].asString(), e.sha512, 64);
}
}  // namespace

const char *checkName(Check c) {
  switch (c) {
    case Check::Ok: return "ok";
    case Check::Unsigned: return "unsigned";
    case Check::UntrustedKey: return "signed with an unknown key";
    case Check::BadSignature: return "bad signature";
    case Check::BadCatalog: return "not a catalog";
  }
  return "?";
}

const Entry *Catalog::find(const std::string &id) const {
  for (auto &g : games)
    if (g.id == id) return &g;
  return nullptr;
}

static Check signedStore(const std::string &text, const std::vector<uint8_t> &sig, const char *&signer) {
  switch (loader::verifyDetached(reinterpret_cast<const uint8_t *>(text.data()), text.size(), sig.data(), sig.size(),
                                 &signer, "store")) {
    case loader::Error::None: break;
    case loader::Error::UntrustedKey:
    case loader::Error::BadCert: return Check::UntrustedKey;
    case loader::Error::BadSignature: return Check::BadSignature;
    default: return Check::Unsigned;
  }
  return Check::Ok;
}

Check parse(const std::string &text, const std::vector<uint8_t> &sig, const std::string &url, Catalog &out, uint8_t arch) {
  out = Catalog{};
  const char *signer = nullptr;
  const auto status = signedStore(text, sig, signer);
  if (status != Check::Ok) return status;
  out.signer = signer ? signer : "";
  json::Value root;
  if (!json::parse(text, root) || root["format"].asNumber(-1) != 0 || root["games"].kind != json::Value::Array)
    return Check::BadCatalog;
  out.date = root["date"].asString();
  for (auto &g : root["games"].items) {
    Entry e;
    if (entry(g, url, arch, e) && !out.find(e.id)) out.games.push_back(e);
  }
  return Check::Ok;
}

static Check signedProjection(const std::string &text, const std::vector<uint8_t> &sig, uint8_t expected,
                              size_t limit, json::Value &root, const char *&signer) {
  if ((expected != 1 && expected != 2) || text.empty() || text.size() > limit) return Check::BadCatalog;
  const auto status = signedStore(text, sig, signer);
  if (status != Check::Ok) return status;
  return json::parse(text, root) && root["format"].asNumber(-1) == expected ? Check::Ok : Check::BadCatalog;
}

Check parseIndex(const std::string &text, const std::vector<uint8_t> &sig, Index &out, uint8_t expected) {
  json::Value root;
  const char *signer = nullptr;
  const auto status = signedProjection(text, sig, expected, 1024, root, signer);
  if (status != Check::Ok) return status;
  Index index;
  index.format = expected;
  index.revision = root["revision"].asString();
  uint8_t digest[32];
  for (const char c : index.revision)
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return Check::BadCatalog;
  index.date = root["date"].asString();
  if (!hex(index.revision, digest, sizeof digest) || index.date.size() != 10 ||
      !boundedInt(root["total"], 0, 1000000, index.total) ||
      !boundedInt(root["pages"], 0, index.total, index.pages) ||
      index.pages < (index.total + 7)/8) return Check::BadCatalog;
  out = std::move(index);
  return Check::Ok;
}

static Check parseGroup(const std::string &text, const std::vector<uint8_t> &sig, const Index &index,
                        uint32_t page, bool system, Catalog &out, uint8_t arch) {
  json::Value root;
  const char *signer = nullptr;
  const auto status = signedProjection(text, sig, index.format, system ? 16384 : 8192, root, signer);
  if (status != Check::Ok) return status;
  if (root["revision"].asString() != index.revision ||
      (!system && (page == 0 || page > index.pages || root["page"].asNumber(-1) != page)))
    return Check::BadCatalog;
  const auto &games = root["games"];
  if (games.kind != json::Value::Array || games.items.size() > 8 || (!system && games.items.empty()))
    return Check::BadCatalog;
  Catalog result;
  result.date = index.date;
  result.signer = signer ? signer : "";
  const auto gameMax = index.format == 2 ? kNativeGameMax : kSmallPackageMax;
  for (const auto &game : games.items) {
    Entry e;
    if (!entry(game, "", arch, e, !system, gameMax) || (e.system || e.driver) != system || result.find(e.id) ||
        (system && e.url.compare(0, 8, "https://") != 0)) return Check::BadCatalog;
    result.games.push_back(std::move(e));
  }
  out = std::move(result);
  return Check::Ok;
}

Check parsePage(const std::string &text, const std::vector<uint8_t> &sig, const Index &index,
                uint32_t page, Catalog &out, uint8_t arch) {
  return parseGroup(text, sig, index, page, false, out, arch);
}

Check parseSystem(const std::string &text, const std::vector<uint8_t> &sig, const Index &index,
                  Catalog &out, uint8_t arch) {
  return parseGroup(text, sig, index, 0, true, out, arch);
}

Check parseDetail(const std::string &text, const std::vector<uint8_t> &sig, const Index &index,
                  const std::string &id, Entry &out, uint8_t arch) {
  json::Value root;
  const char *signer = nullptr;
  const auto status = signedProjection(text, sig, index.format, 16384, root, signer);
  if (status != Check::Ok) return status;
  Entry e;
  const auto gameMax = index.format == 2 ? kNativeGameMax : kSmallPackageMax;
  if (root["revision"].asString() != index.revision || !entry(root["game"], "", arch, e, false, gameMax) ||
      e.id != id || e.system || e.driver || e.url.compare(0, 8, "https://") != 0) return Check::BadCatalog;
  out = std::move(e);
  return Check::Ok;
}

const char *systemMisfit(const Entry &e, uint8_t arch, uint32_t system_version) {
  if (!(e.archs & (1u << arch))) return "arch";
  if (e.abi_major != ARC_ABI_MAJOR || e.abi_minor > ARC_ABI_MINOR) return "abi";
  if (loader::packVersion(e.manifest.min_os) > system_version) return "system";
  return nullptr;
}

const Entry *pickDriver(const Catalog &c, uint8_t provides, uint8_t version, uint32_t hardware, uint8_t arch,
                        uint32_t system_version) {
  const int i = loader::pickDriver(c.games.size(), provides, version, hardware, [&](size_t i) {
    const Entry &e = c.games[i];
    return e.driver && !systemMisfit(e, arch, system_version) ? &e.facts : nullptr;
  });
  return i < 0 ? nullptr : &c.games[size_t(i)];
}

bool urlAllowed(const char *url, const char *hosts, bool allow_http) {
  std::string u = url ? url : "";
  size_t start;
  if (u.compare(0, 8, "https://") == 0) start = 8;
  else if (allow_http && u.compare(0, 7, "http://") == 0) start = 7;
  else return false;
  const size_t end = u.find_first_of(":/?#", start);
  std::string host = u.substr(start, end == std::string::npos ? std::string::npos : end - start);
  if (host.empty() || host.find('@') != std::string::npos) return false;
  for (auto &c : host) c = char(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
  const std::string list = std::string(",") + (hosts ? hosts : "") + ",";
  return list.find("," + host + ",") != std::string::npos;
}

}  // namespace arclet::store
