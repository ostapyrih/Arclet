// Store catalog (spec 7.1): catalog.json + catalog.json.sig on GitHub Pages.
// Portable: parsing, the signature, and whether a game suits this console.
//
//   {"format": 0, "date": "2026-12-12",
//    "games": [{"id": "snake", "version": "0.1.0",
//               "name": {"en": "Snake", "uk": "Змійка"}, "description": {"en": "...", "uk": "..."},
//               "author": "Arclet", "genre": "arcade", "license": "MIT", "source_url": "https://...",
//               "abi": "1.0", "arch": ["esp32", "esp32s3"],
//               "manifest": "<hex of the package's signed ArcManifest>",
//               "url": "games/snake-0.1.0.arc", "size": 2152, "sha512": "<128 hex>"}]}
//
// The .sig file is an ArcSignature over the exact bytes of catalog.json, by a root key
// or by a key a root vouched for under the name "store" (ArcCert first). A relative
// game url is resolved against the catalog's own url. The .arc itself is signed too:
// the console checks the hash from the catalog and then the module's own signature.
#pragma once
#include <stdint.h>

#include <string>
#include <vector>

#include <arclet/arc_format.h>

#include "kernel/loader/driver_pick.h"

namespace arclet::store {

// Exact signed package bytes, not installed-code RAM. System modules and
// internal game downloads retain the prior under-16-MB Store envelope.
constexpr uint32_t kSmallPackageMax = 15'999'999;
constexpr uint32_t kNativeGameMax = 128u * 1024 * 1024;

struct Entry {
  std::string id, version_text, name_en, name_uk, desc_en, desc_uk, author, genre, license, source_url;
  std::string icon_base64;  // optional: base64-encoded 16x16 RGB332 icon for the game tile
  uint32_t version = 0;     // major << 16 | minor << 8 | patch
  uint16_t abi_major = 0, abi_minor = 0;
  uint32_t archs = 0;       // 1 << ARC_ARCH_*
  // The package's own signed manifest, copied by the publisher: the console admits the
  // catalog entry by the same rule as the package (loader/fit.h fitManifest).
  ArcManifest manifest = {};
  std::string url;
  bool system = false;  // "kind": "system": an app such as the Store, not a game
  bool driver = false;  // "kind": "driver": a driver such as soft3d (in the system list)
  // A driver's "driver": {"provides": "render3d", "version": 1, "priority": 0,
  // "hardware": ["color-display"]}, the facts of its ArcDriverManifest (driver_pick.h).
  loader::DriverFacts facts;
  uint32_t size = 0;
  uint8_t sha512[64] = {};
};

struct Catalog {
  std::string date, signer;
  std::vector<Entry> games;
  const Entry *find(const std::string &id) const;
};

enum class Check { Ok, Unsigned, UntrustedKey, BadSignature, BadCatalog };
const char *checkName(Check c);

// Entries with a malformed field are skipped, not fatal: one bad game must not hide the rest.
Check parse(const std::string &json, const std::vector<uint8_t> &sig, const std::string &catalog_url, Catalog &out,
            uint8_t arch = 0);

// Signed manifest and bounded projections. V2 alone advertises large native packages.
struct Index {
  std::string revision, date;
  uint32_t pages = 0, total = 0;
  uint8_t format = 1;
};
Check parseIndex(const std::string &text, const std::vector<uint8_t> &sig, Index &out, uint8_t expected = 1);
Check parsePage(const std::string &text, const std::vector<uint8_t> &sig, const Index &index,
                uint32_t page, Catalog &out, uint8_t arch);
Check parseSystem(const std::string &text, const std::vector<uint8_t> &sig, const Index &index,
                  Catalog &out, uint8_t arch);
Check parseDetail(const std::string &text, const std::vector<uint8_t> &sig, const Index &index,
                  const std::string &id, Entry &out, uint8_t arch);

// Why this console cannot install the game, before the manifest checks (fitManifest
// with manifestOf): "arch", "abi" or "system". nullptr = fine.
const char *systemMisfit(const Entry &e, uint8_t arch, uint32_t system_version);
// The catalog driver to use for `provides` at `version` on this hardware: the same rule
// as the kernel (driver_pick.h), among drivers that pass systemMisfit. nullptr if none.
const Entry *pickDriver(const Catalog &c, uint8_t provides, uint8_t version, uint32_t hardware, uint8_t arch,
                        uint32_t system_version);
inline const ArcManifest &manifestOf(const Entry &e) { return e.manifest; }

// The online API (spec 7.4): may a game with these hosts ("a.org,b.net") fetch this url?
// https only (http too in developer builds), exact host match, no user@ part.
bool urlAllowed(const char *url, const char *hosts, bool allow_http);

}  // namespace arclet::store
