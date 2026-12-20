#include "kernel/import_registry.h"

#include "engine/api.h"
#include "kernel/j2me.h"
#include "kernel/volumes.h"
#include "launcher/launcher.h"
#include "system/java_host.h"

#include <algorithm>
#include <cstring>

namespace arclet::imported {

std::string packagePath(Runtime runtime, std::string_view id) {
  if (!validId(runtime, id)) return {};
  return "/games/" + std::string(id) + std::string(formatOf(runtime)->suffix);
}

InstallResult install(Runtime expectedRuntime, uint32_t size, hal::Fs::Source source, void *ctx,
                      const InstallOptions &opts) {
  // Select an adapter using the package itself, then require agreement with the
  // command. Magic is only a discriminator; that adapter still verifies the
  // entire package, size and derived ID before making it visible in the library.
  if (!formatOf(expectedRuntime) || !source || (opts.expected && !validId(expectedRuntime, opts.expected)))
    return {Install::Invalid};
  struct Input {
    hal::Fs::Source source;
    void *ctx;
    std::array<uint8_t, 4> prefix;
    size_t position = 0;
  } input{source, ctx, {}};
  if (size <= input.prefix.size()) return {Install::Invalid};
  if (!source(ctx, input.prefix.data(), input.prefix.size())) return {Install::Interrupted};
  const auto *end = std::end(kFormats);
  const auto *readFormat = std::find_if(std::begin(kFormats), end, [&](const Format &format) {
    return format.magic == input.prefix;
  });
  if (readFormat == end || readFormat->runtime != expectedRuntime) return {Install::Invalid};

  const auto replay = [](void *ctx, uint8_t *out, size_t count) {
    auto &in = *static_cast<Input *>(ctx);
    const auto n = std::min(count, in.prefix.size() - in.position);
    if (n) {
      memcpy(out, in.prefix.data() + in.position, n);
      in.position += n;
    }
    return count == n || in.source(in.ctx, out + n, count - n);
  };
  if (readFormat->runtime == Runtime::JavaMe) return j2me_host::installPackage(size, replay, &input, opts);
  return {Install::Invalid};
}

void scan(std::vector<library::Game> &out) { j2me_host::scan(out); }
void adoptLegacy() { j2me_host::adoptLegacy(); }

std::vector<uint8_t> icon(const library::Game &g) {
  return g.runtime == Runtime::JavaMe ? j2me_host::icon(g) : std::vector<uint8_t>{};
}

void removeIcon(const library::Game &g) {
  if (g.runtime == Runtime::JavaMe) j2me_host::removeIcon(volumes::disk(g.card), g.path);
}

void moveIcon(const library::Game &g) {
  if (g.runtime == Runtime::JavaMe) j2me_host::moveIcon(g.path, g.card);
}

const char *missing(const library::Game &g, bool ukrainian) {
  if (!g.incompatible) return "";
  return g.runtime == Runtime::JavaMe ? (ukrainian ? "Перевстанови JAR" : "Reinstall JAR")
                                      : (ukrainian ? "Перевстанови гру" : "Reinstall game");
}

bool prepare(Runtime runtime, launcher::LauncherHost &host) {
  if (runtime != Runtime::JavaMe) return false;
  engine::beginGame();
  const bool ready = launcher::prepareJavaRuntime(&engine::sys(), host);
  engine::endGame();
  return ready;
}

RunResult run(const library::Game &g) {
  if (g.runtime != Runtime::JavaMe) return {};
  const auto code = j2me_host::run(g);
  return {code, code == ARC_JAVA_NO_MEMORY};
}

}  // namespace arclet::imported
