#pragma once
#include "hal/storage.h"
#include "storage_types.h"

#include <array>
#include <string_view>

namespace arclet {
namespace library { struct Game; }
namespace launcher { class LauncherHost; }

namespace imported {

// Runtime is independent of the installed filename or player-set metadata. For
// installed games it comes from the adapter that inspected the package.
enum class Runtime : uint8_t { Native = 0, JavaMe = 1, Unknown };
struct Format {
  Runtime runtime;
  std::string_view format, name, suffix, idPrefix;
  std::array<uint8_t, 4> magic;
  uint8_t idDigits, legacyIdDigits;
};

inline constexpr Format kFormats[] = {
    {Runtime::JavaMe, "j2p", "j2me", ".j2p", "java-", {'J', '2', 'P', 'K'}, 16, 8},
};

inline const Format *formatOf(Runtime runtime) {
  for (const auto &format : kFormats)
    if (format.runtime == runtime) return &format;
  return nullptr;
}

// A field pointer is null only if the field is absent. The protocol is strict
// about types and pairs; the one untyped legacy path is pinned to Java, not
// "try every adapter" if another package format is added later.
inline Runtime declared(const std::string_view *format, const std::string_view *runtime) {
  if (!format && !runtime) return Runtime::JavaMe;
  if (!format || !runtime) return Runtime::Unknown;
  for (const auto &entry : kFormats)
    if (*format == entry.format && *runtime == entry.name) return entry.runtime;
  return Runtime::Unknown;
}

inline bool validId(Runtime runtime, std::string_view id) {
  const auto *format = formatOf(runtime);
  if (!format || id.substr(0, format->idPrefix.size()) != format->idPrefix) return false;
  id.remove_prefix(format->idPrefix.size());
  return (id.size() == format->idDigits || id.size() == format->legacyIdDigits) &&
         id.find_first_not_of("0123456789abcdef") == std::string_view::npos;
}

std::string packagePath(Runtime runtime, std::string_view id);
enum class Install { Ok, Invalid, NoRoom, Interrupted, WriteFailed };
struct InstallResult {
  Install status;
  uint64_t missing = 0;
};
// Local receipt policy (not sent to the server), provided by the caller.
struct InstallOptions {
  const char *expected = nullptr;  // required for network jobs
  void (*onTitle)(const char *) = nullptr;
  const std::vector<uint8_t> *icon = nullptr;
  uint32_t reserve = 0;  // additional space to keep free after staging
  volumes::Destination destination = volumes::Destination::DeviceDefault;
};

InstallResult install(Runtime expectedRuntime, uint32_t size, hal::Fs::Source source, void *ctx,
                      const InstallOptions &opts = {});
void scan(std::vector<library::Game> &out);
void adoptLegacy();
std::vector<uint8_t> icon(const library::Game &g);
void removeIcon(const library::Game &g);
void moveIcon(const library::Game &g);
const char *missing(const library::Game &g, bool ukrainian);
bool prepare(Runtime runtime, launcher::LauncherHost &host);
struct RunResult { int code = -1; bool noMemory = false; };
RunResult run(const library::Game &g);

}  // namespace imported
}  // namespace arclet
