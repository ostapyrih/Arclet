// Exercise the firmware boot decision without touching a real OTA partition.
#include "kernel/update/boot.h"
#include "hal/hal.h"
#include "hal/storage.h"

#include <cassert>
#include <cstdio>
#include <map>

namespace {
std::map<std::string, std::string> keys;
std::string calls;
int result;
}

namespace arclet::hal {
void log(const char *fmt, ...) {
  va_list args;
  va_start(args, fmt);
  vprintf(fmt, args);
  va_end(args);
}
namespace kv {
std::string getStr(const char *key, const char *fallback) { return keys.count(key) ? keys.at(key) : fallback; }
void setStr(const char *key, const char *value) { keys[key] = value; }
}
namespace ota {
int confirm() { calls += 'C'; return result; }
int rollback() { calls += 'R'; return result; }
const char *runningSlot() { return "system_b"; }
}
}  // namespace arclet::hal

int main() {
  using arclet::hal::ota::State;
  using arclet::update::afterBoot;
  using arclet::update::Boot;
  assert(afterBoot(State::Stable, true, "1") == Boot::Normal);
  const std::map<std::string, std::string> marker{{"upd_from", "1"}, {"upd_to", "hash"}};
  keys = marker;
  assert(afterBoot(State::Unknown, true, "1") == Boot::Failed);
  assert(afterBoot(State::Stable, true, "2") == Boot::Failed);
  assert(keys == marker && calls.empty());

  for (int rc : {-1, 0}) {
    result = rc;
    calls.clear();
    assert(afterBoot(State::Pending, false, "2") == Boot::Failed);
    assert(calls == "R" && keys == marker);
  }
  result = 1;
  calls.clear();
  assert(afterBoot(State::Pending, true, "2") == Boot::Failed);
  assert(calls == "C" && keys == marker);
  calls.clear();
  assert(afterBoot(State::Stable, true, "1") == Boot::RolledBack);
  assert(keys.at("upd_from").empty() && keys.at("upd_bad") == "hash" && calls.empty());
  assert(afterBoot(State::Stable, true, "1") == Boot::Normal);

  keys = marker;
  result = 0;
  assert(afterBoot(State::Pending, true, "2") == Boot::Updated);
  assert(calls == "C" && keys.at("upd_from").empty() && !keys.count("upd_bad"));
  assert(afterBoot(State::Stable, true, "2") == Boot::Normal);
  assert(calls == "C");
  puts("OTA boot decision tests passed");
}
