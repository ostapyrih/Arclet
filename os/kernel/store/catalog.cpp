#include <arclet/files_abi.h>
#include "kernel/store/catalog.h"

#include <stdlib.h>
#include <string.h>

#include <arclet/system_api.h>

#include "kernel/json.h"
#include "kernel/native_abi.h"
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
const Name kButtons[] = {{"up", ARC_BTN_UP},       {"down", ARC_BTN_DOWN},     {"left", ARC_BTN_LEFT},
                         {"right", ARC_BTN_RIGHT}, {"a", ARC_BTN_A},           {"b", ARC_BTN_B},
                         {"x", ARC_BTN_X},         {"y", ARC_BTN_Y},           {"l1", ARC_BTN_L1},
                         {"r1", ARC_BTN_R1},       {"l2", ARC_BTN_L2},         {"r2", ARC_BTN_R2},
                         {"start", ARC_BTN_START}, {"select", ARC_BTN_SELECT}, {"l3", ARC_BTN_L3},
                         {"r3", ARC_BTN_R3},       {"dpad", ARC_BTN_DPAD},     {"core", ARC_BTN_CORE}};
const Name kFeatures[] = {{"audio", ARC_FEAT_AUDIO}, {"net", ARC_FEAT_NET}, {"sd", ARC_FEAT_SD}, {"rumble", ARC_FEAT_RUMBLE}, {"local", ARC_FEAT_LOCAL}, {"match", ARC_FEAT_MATCH}, {"server", ARC_FEAT_SERVER},
                          {"cloud-database", ARC_FEAT_CLOUD_DATABASE}, {"cloud-files", ARC_FEAT_CLOUD_FILES}, {"3d", ARC_FEAT_3D}};
const Name kArchs[] = {{"esp32", 1u << ARC_ARCH_XTENSA_ESP32}, {"esp32s3", 1u << ARC_ARCH_XTENSA_ESP32S3},
                       {"riscv32", 1u << ARC_ARCH_RISCV32}};
const Name kDisplays[] = {{"mono", ARC_MODE_MONO}, {"color", ARC_MODE_COLOR}};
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

bool safeId(const std::string &id) {  // it becomes a file name
  for (char c : id)
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
  return true;
}

bool entry(const json::Value &g, const std::string &base, uint8_t arch, Entry &e, bool summary = false) {
  e.id = g["id"].asString();
  if (!safeId(e.id)) return false;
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
  e.min_system = update::parseVersion(g["min_system"].asString("0.0.0"));
  bool ok = true;
  e.archs = bits(g["arch"], kArchs, ok);
  e.display_modes = uint8_t(bits(g["display"], kDisplays, ok));
  e.buttons = bits(g["requires"]["buttons"], kButtons, ok);
  e.needs = bits(g["requires"]["features"], kFeatures, ok);
  e.uses = bits(g["uses"]["features"], kFeatures, ok) | e.needs;
  if (g["match"].asString() == "required") e.needs |= ARC_FEAT_MATCH;
  if (!g["match"].isNull()) e.uses |= ARC_FEAT_MATCH;
  if (g["server"].asNumber(0) == 1) e.uses |= ARC_FEAT_SERVER;
  if (!g["world"].isNull()) { e.needs |= ARC_FEAT_WORLD; e.uses |= ARC_FEAT_WORLD; }
  if (!g["sessions"].isNull()) { e.needs |= ARC_FEAT_SESSIONS; e.uses |= ARC_FEAT_SESSIONS; }
  e.axes = uint8_t(g["requires"]["axes"].asNumber(0));
  e.ram = uint32_t(g["ram"].asNumber(0));
  e.system = g["kind"].asString() == "system";
  e.driver = g["kind"].asString() == "driver";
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
  if (summary) {
    const double size = g["size"].asNumber(0);
    if (!ok || size < 1 || size >= 16e6 || !e.version || !e.archs || !e.display_modes) return false;
    e.size = uint32_t(size);
    return true;
  }
  const json::Value *download = &g;
  for (const auto &a : kArchs)
    if (a.bits == (1u << arch) && !g["downloads"][a.name].isNull()) download = &g["downloads"][a.name];
  e.url = update::resolveUrl(base, (*download)["url"].asString());
  const double size = (*download)["size"].asNumber(0);
  e.size = uint32_t(size);
  return ok && !e.id.empty() && e.id.size() < sizeof(ArcManifest{}.id) && e.version && e.archs && e.display_modes &&
         !(*download)["url"].asString().empty() && size > 0 && size < 16e6 && hex((*download)["sha512"].asString(), e.sha512, 64);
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

static Check signedV1(const std::string &text, const std::vector<uint8_t> &sig,
                      size_t limit, json::Value &root, const char *&signer) {
  if (text.empty() || text.size() > limit) return Check::BadCatalog;
  const auto status = signedStore(text, sig, signer);
  if (status != Check::Ok) return status;
  return json::parse(text, root) && root["format"].asNumber(-1) == 1 ? Check::Ok : Check::BadCatalog;
}

static bool boundedInt(const json::Value &value, uint32_t min, uint32_t max, uint32_t &out) {
  const double n = value.asNumber(-1);
  if (!(n >= double(min) && n <= double(max)) || n != double(uint32_t(n))) return false;
  out = uint32_t(n);
  return true;
}

Check parseIndex(const std::string &text, const std::vector<uint8_t> &sig, Index &out) {
  json::Value root;
  const char *signer = nullptr;
  const auto status = signedV1(text, sig, 1024, root, signer);
  if (status != Check::Ok) return status;
  Index index;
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
  const auto status = signedV1(text, sig, system ? 16384 : 8192, root, signer);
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
  for (const auto &game : games.items) {
    Entry e;
    if (!entry(game, "", arch, e, !system) || (e.system || e.driver) != system || result.find(e.id) ||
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
  const auto status = signedV1(text, sig, 16384, root, signer);
  if (status != Check::Ok) return status;
  Entry e;
  if (root["revision"].asString() != index.revision || !entry(root["game"], "", arch, e) ||
      e.id != id || e.system || e.driver || e.url.compare(0, 8, "https://") != 0) return Check::BadCatalog;
  out = std::move(e);
  return Check::Ok;
}

const char *systemMisfit(const Entry &e, uint8_t arch, uint32_t system_version) {
  if (!(e.archs & (1u << arch))) return "arch";
  if (!native_abi::accepts(e.abi_major, e.abi_minor)) return "abi";
  if (e.min_system > system_version) return "system";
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

ArcManifest manifestOf(const Entry &e) {
  ArcManifest m = {};
  m.magic = ARC_MANIFEST_MAGIC;
  m.game_version = e.version;
  m.display_modes = e.display_modes;
  m.axes_required = e.axes;
  m.buttons_required = e.buttons;
  m.needs = e.needs;
  m.uses = e.uses;
  m.ram_min = e.ram;
  strncpy(m.id, e.id.c_str(), sizeof m.id - 1);
  strncpy(m.title_en, e.name_en.c_str(), sizeof m.title_en - 1);
  strncpy(m.title_uk, e.name_uk.c_str(), sizeof m.title_uk - 1);
  strncpy(m.author, e.author.c_str(), sizeof m.author - 1);
  return m;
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
