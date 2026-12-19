// Game Loader (spec 2.4, 5.1): .arc modules. Picks the code segment of this
// chip's architecture, relocates code into executable RAM and data into DRAM.
// Portable: memory comes from the HAL.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string_view>

#include <arclet/arc_format.h>
#include <arclet/system_api.h>

#include "kernel/loader/driver_pick.h"
#include "kernel/loader/fit.h"
#include "system/system_app.h"

namespace arclet::loader {

enum class Error {
  None,
  BadHeader,
  AbiMismatch,
  Truncated,
  NoExecMemory,
  NoDataMemory,
  BadReloc,
  Unsigned,       // no signature, and this is not a developer build
  BadSignature,   // signature does not match the contents
  UntrustedKey,   // signed with a key this firmware does not trust
  BadCert,        // publisher certificate not signed by a trusted root
  WrongDisplay,   // the game does not support this display type
  WrongArch,      // no code for this chip in the module
  NoDataBlock,    // enough DRAM in total, but no single block large enough
  TestExpired,    // missing time, not yet valid or expired private-test permit
  NeedsSystem,    // needs a newer OS: its ACMP minimum or system manifest, or a permission unknown here
};
const char *errorName(Error e);
uint32_t systemVersion();  // this firmware's Arclet OS version, as fit() compares it

struct Info {
  ArcManifest manifest = {};
  ArcSegment segment = {};       // the one for this architecture (arch 0 = none)
  ArcFlashLayout flash = {};
  const char *signer = nullptr;  // "project", "dev", or the publisher's name; nullptr = unsigned
  bool releasePublisher = false;  // verified publisher certificate chains to a release-trusted root
  char signer_buf[40] = {};
  char cert_name[24] = {};       // signed through a publisher certificate: its name; "" = by a root itself
  uint32_t permissions = 0;      // a system app: ARC_PERM_*
  uint32_t min_system = 0;       // ACMP minimum Arclet OS (0x00MMmmpp); 0 = no record
  DriverFacts driver = {};       // a driver: what it provides and needs (driver_pick.h)
};

// The system app's own part of the manifest (system_app.h): what it may do and the OS it
// needs. block: the manifest_size - sizeof(ArcManifest) bytes after ArcManifest; none for an
// app published before permissions existed.
Error checkSystem(const uint8_t *block, size_t size, uint32_t &permissions);

// May a module, as verified, use the system apps' privileged API (system_app.h)? Signed by
// a root key itself, or by a key a root vouched for as "system" or "store"; an unsigned
// one only in developer builds.
bool systemTrusted(const Info &info);

// Reads the manifest only (no signature check): for the library list.
bool hasManifest(const ArcHeader &header, size_t file_size);
bool checkManifest(ArcManifest &manifest);  // also terminates the display strings
bool peek(const uint8_t *image, size_t size, ArcManifest &out);

// Kernel-only origin of a verified native package. Never supplied by a game
// or appended to the public SDK request ABI.
struct GameServiceLaunch {
  enum class Origin : uint8_t { None, Store, Development, Testers };
  Origin origin = Origin::None;
  char game[28] = {};
  uint32_t version = 0;
  uint8_t digest[64] = {};
  bool active() const { return origin != Origin::None && game[0]; }
};

// Checks signature, certificate and manifest without loading anything.
// display_modes: ARC_MODE_* of this console.
Error verify(const uint8_t *image, size_t size, uint32_t display_modes, Info &info);
// Same package checks, using bounded reads. Runtime RAM is checked when launching.
// LocalUsbGame is supplied only by the boot-scoped USB receiver/launcher.
enum class InstallSource { Normal, LocalUsbGame };
Error verifyInstall(FILE *file, size_t size, uint32_t display_modes, Info &info,
                    InstallSource source = InstallSource::Normal, const uint8_t *localKey = nullptr);

// A detached signature (an ArcSignature, 72 bytes) over msg by a root key: the project
// key, or the dev key in developer builds. Used for the firmware manifest and the store
// catalog. With cert_name, an ArcCert may come first (128 + 72 bytes): a key a root
// vouched for under exactly that name (the store's CI key, so the root stays offline).
// signer: the root's name.
Error verifyDetached(const uint8_t *msg, size_t len, const uint8_t *sig, size_t sig_len, const char **signer,
                     const char *cert_name = nullptr);

struct Module {
  bool privateTest = false;
  bool transientSaves = false;
  uint64_t testDeadlineUs = 0;
  // Original authenticated Testers identity. Runtime/save identity is still
  // test_<hash> and all generic feature permissions remain zeroed.
  uint32_t cloudFeatures = 0;
  char databaseGame[28] = {};
  uint8_t databaseDigest[64] = {};
  GameServiceLaunch serviceLaunch;
  bool testExpired(uint64_t nowUs) const { return privateTest && nowUs >= testDeadlineUs; }
  char name[28] = {};
  uint32_t *text = nullptr;  // owned executable RAM
  uint8_t *data = nullptr;   // DRAM: data followed by bss
  uint32_t text_size = 0, data_size = 0, bss_size = 0;
  GameMainFn entry = nullptr;
  Info info;
  FILE *resource_file = nullptr;     // borrowed until the game exits
  const uint8_t *resource_bytes = nullptr;
  void (*release_flash)() = nullptr; // releases the inactive slot lease

  uintptr_t textAddress() const {
    return release_flash ? uintptr_t(entry) - info.segment.entry : uintptr_t(text);
  }
};

// Call only after loadNativeFile has verified and loaded this same file.
// localDevelopment is trusted supervisor state, never a package flag.
bool rememberInstalledGameServices(FILE *file, size_t size, Module &module, bool localDevelopment,
                                  const uint8_t *alreadyVerifiedDigest = nullptr);

// Verifies, copies and relocates a module image. On success the module is ready to call.
Error load(const uint8_t *image, size_t size, Module &out, uint32_t display_modes);
Error loadFile(FILE *file, size_t size, Module &out, uint32_t display_modes);
Error loadVerifiedFile(FILE *file, Module &out);
// An online-only, one-run grant. The signed package identity is retained
// inside the grant, not taken from the downloaded file or caller at load.
class TestGrant {
 public:
  Error authorize(std::string_view game, std::string_view pin, std::string_view permit,
                  uint64_t serverTime, uint64_t requestedUs, uint64_t nowUs, int64_t utc);
  bool valid(uint64_t nowUs, int64_t utc) const {
    return nowUs >= requestedUs_ && nowUs < deadlineUs_ && utc > 0 &&
           uint64_t(utc) >= issued_ && uint64_t(utc) < expires_;
  }
 private:
  friend Error loadTest(FILE *, const TestGrant &, Module &, uint32_t, uint64_t, int64_t, void (*)(const Module &));
  uint8_t digest_[64] = {};
  char game_[sizeof(ArcManifest::id)] = {};
  uint64_t requestedUs_ = 0, deadlineUs_ = 0, issued_ = 0, expires_ = 0;
};
Error loadTest(FILE *, const TestGrant &, Module &, uint32_t modes, uint64_t nowUs, int64_t utc,
               void (*beforeAcquireMemory)(const Module &) = nullptr);
int32_t readResource(const Module &m, uint32_t offset, void *buf, uint32_t size);
void unload(Module &m);

}  // namespace arclet::loader
