// Game Loader, variant A (spec 2.4): code relocated into IRAM, data into DRAM.
#pragma once
#include <stddef.h>
#include <stdint.h>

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
};
const char *errorName(Error e);

struct Module {
  char name[28];
  uint32_t *text = nullptr;  // IRAM
  uint8_t *data = nullptr;   // DRAM: data followed by bss
  uint32_t text_size = 0, data_size = 0, bss_size = 0;
  GameMainFn entry = nullptr;
};

// Copies and relocates a module image. On success the module is ready to call.
Error load(const uint8_t *image, size_t size, Module &out);
void unload(Module &m);

}  // namespace arclet::loader
