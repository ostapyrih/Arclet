#include "kernel/update/boot.h"

#include "hal/hal.h"
#include "hal/storage.h"

namespace arclet::update {

Boot afterBoot(hal::ota::State state, bool healthy, const char *version) {
  if (state == hal::ota::State::Unknown) {
    hal::log("[update] cannot verify running image state\n");
    return Boot::Failed;
  }
  if (state == hal::ota::State::Pending) {
    if (!healthy) {
      hal::log("[update] self-check failed: attempting rollback\n");
      const int result = hal::ota::rollback();
      // A successful rollback reboots. Never confirm on this path, even
      // if a port unexpectedly returns zero. Preserve both recovery keys.
      hal::log("[update] rollback returned %d without reboot\n", result);
      return Boot::Failed;
    }
    const int result = hal::ota::confirm();
    if (result != 0) {
      hal::log("[update] confirmation failed: %d\n", result);
      return Boot::Failed;
    }
    hal::kv::setStr("upd_from", "");
    hal::log("[update] self-check passed: %s is kept (%s)\n", version, hal::ota::runningSlot());
    return Boot::Updated;
  }

  // A marker alone is not evidence of rollback (e.g. reset after confirm
  // but before clearing it). Only the original version can report a return.
  const auto from = hal::kv::getStr("upd_from", "");
  if (from.empty()) return Boot::Normal;
  if (from != version) {
    hal::log("[update] unresolved update marker: not running the previous version\n");
    return Boot::Failed;
  }
  hal::kv::setStr("upd_bad", hal::kv::getStr("upd_to", "").c_str());
  hal::kv::setStr("upd_from", "");
  hal::log("[update] the new system did not start: %s is back\n", version);
  return Boot::RolledBack;
}

}  // namespace arclet::update
