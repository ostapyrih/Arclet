// Game Loader, variant A (spec 2.4): code relocated into IRAM, data into DRAM.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include <arclet/arc_format.h>
#include <arclet/system_api.h>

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
  WrongDisplay,   // the game does not support this display type
  NoRamBudget,    // not enough free DRAM for what the game says it needs
};
const char *errorName(Error e);

struct Module {
  char name[28];
  uint32_t *text = nullptr;  // IRAM
  uint8_t *data = nullptr;   // DRAM: data followed by bss
  uint32_t text_size = 0, data_size = 0, bss_size = 0;
  GameMainFn entry = nullptr;
  ArcMeta meta = {};       // zero (magic 0) for format v0 files
  const char *signer = nullptr;  // trusted key name, or nullptr when unsigned
};

// Checks the signature and the metadata without loading anything.
// display_modes: ARC_MODE_* of this console.
Error verify(const uint8_t *image, size_t size, uint32_t display_modes, ArcMeta *meta, const char **signer);

// Copies and relocates a module image. On success the module is ready to call.
Error load(const uint8_t *image, size_t size, Module &out, uint32_t display_modes);
void unload(Module &m);

}  // namespace arclet::loader
