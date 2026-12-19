// Store catalog (spec 7.1): catalog.json + catalog.json.sig on GitHub Pages.
// Portable: parsing, the signature, and whether a game suits this console.
//
//   {"format": 0, "date": "2026-12-12",
//    "games": [{"id": "snake", "version": "0.1.0",
//               "name": {"en": "Snake", "uk": "Змійка"}, "description": {"en": "...", "uk": "..."},
//               "author": "Arclet", "genre": "arcade", "license": "MIT", "source_url": "https://...",
//               "abi": "0.0", "min_system": "0.1.0", "arch": ["esp32", "esp32s3"],
//               "display": ["mono", "color"], "requires": {"buttons": ["dpad"], "axes": 0, "features": []},
//               "uses": {"features": ["net"]}, "ram": 12000,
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

struct Entry {
  std::string id, version_text, name_en, name_uk, desc_en, desc_uk, author, genre, license, source_url;
  std::string icon_base64;  // optional: base64-encoded 16x16 RGB332 icon for the game tile
  uint32_t version = 0;     // major << 16 | minor << 8 | patch
  uint16_t abi_major = 0, abi_minor = 0;
  uint32_t min_system = 0;  // like version
  uint32_t archs = 0;       // 1 << ARC_ARCH_*
  uint8_t display_modes = 0, axes = 0;  // ARC_MODE_*, analog axes required
  uint32_t buttons = 0, needs = 0, uses = 0, ram = 0;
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

// Signed manifest and bounded projections for Store v1.
struct Index {
  std::string revision, date;
  uint32_t pages = 0, total = 0;
};
Check parseIndex(const std::string &text, const std::vector<uint8_t> &sig, Index &out);
Check parsePage(const std::string &text, const std::vector<uint8_t> &sig, const Index &index,
                uint32_t page, Catalog &out, uint8_t arch);
Check parseSystem(const std::string &text, const std::vector<uint8_t> &sig, const Index &index,
                  Catalog &out, uint8_t arch);
Check parseDetail(const std::string &text, const std::vector<uint8_t> &sig, const Index &index,
                  const std::string &id, Entry &out, uint8_t arch);

// Why this console cannot install the game, before looking at buttons and display
// (those go through caps::check with manifestOf). nullptr = fine.
const char *systemMisfit(const Entry &e, uint8_t arch, uint32_t system_version);
// The catalog driver to use for `provides` at `version` on this hardware: the same rule
// as the kernel (driver_pick.h), among drivers that pass systemMisfit. nullptr if none.
const Entry *pickDriver(const Catalog &c, uint8_t provides, uint8_t version, uint32_t hardware, uint8_t arch,
                        uint32_t system_version);
ArcManifest manifestOf(const Entry &e);

// The online API (spec 7.4): may a game with these hosts ("a.org,b.net") fetch this url?
// https only (http too in developer builds), exact host match, no user@ part.
bool urlAllowed(const char *url, const char *hosts, bool allow_http);

}  // namespace arclet::store
