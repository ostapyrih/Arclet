// Firmware manifest (spec 8.1): firmware.json + firmware.json.sig in a GitHub release.
// Portable: parsing and every check before a byte of the image is downloaded.
//
//   {"format": 0, "version": "0.2.0", "date": "2026-12-12", "abi": "0.0",
//    "changes": {"en": "...", "uk": "..."},
//    "images": {"<board id>": {"url": "firmware-<board id>.bin", "size": 1234567,
//                              "sha512": "<128 hex>", "partitions": "arclet_4mb"}}}
//
// The .sig file is an ArcSignature (72 bytes) over the exact bytes of firmware.json,
// made with a root key (the project key; the dev key is accepted by developer builds).
// A relative image url is resolved against the manifest's own url.
#pragma once
#include <stdint.h>

#include <string>
#include <vector>

namespace arclet::update {

struct Release {
  uint32_t version = 0;  // major << 16 | minor << 8 | patch
  std::string version_text, date, abi, changes_en, changes_uk;
  std::string url;       // the image for this board
  uint32_t size = 0;
  uint8_t sha512[64] = {};
  std::string signer;    // "project" or "dev"
};

enum class Check {
  Ok,
  Unsigned,         // no or malformed signature
  UntrustedKey,
  BadSignature,
  BadManifest,      // not JSON, unknown format, missing fields
  NoImage,          // the release has no image for this board
  WrongPartitions,  // the image expects another flash layout
  NotNewer,         // same or older version: downgrades are refused
};
const char *checkName(Check c);

Check checkManifest(const std::string &json, const std::vector<uint8_t> &sig, const std::string &manifest_url,
                    const char *board, const char *partitions, uint32_t current_version, Release &out);

uint32_t parseVersion(const std::string &s);  // "1.2.3" -> 0x010203; 0 if malformed
std::string versionText(uint32_t v);
std::string resolveUrl(const std::string &base, const std::string &url);

}  // namespace arclet::update
