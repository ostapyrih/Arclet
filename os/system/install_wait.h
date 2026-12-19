// UI-only Store install wait policy. Leaving the screen does not cancel the job.
#pragma once
#include <stdint.h>

namespace arclet {

class InstallWait {
 public:
  static constexpr uint32_t kIdleMs = 120000;
  enum class Result { Waiting, Progress, Done, Failed, Back, TimedOut };

  explicit InstallWait(uint32_t now) : last_progress_(now) {}

  Result poll(uint32_t now, bool mine, bool done, bool failed, int progress, bool back) {
    // An observed terminal result for this request wins even at the deadline.
    if (mine && done) return Result::Done;
    if (mine && failed) return Result::Failed;
    if (back) return Result::Back;
    if (mine && progress > high_water_) {
      high_water_ = progress;
      last_progress_ = now;
    }
    if (now - last_progress_ >= kIdleMs) return Result::TimedOut;
    return mine && progress > 0 ? Result::Progress : Result::Waiting;
  }

 private:
  uint32_t last_progress_;
  int high_water_ = 0;
};

}  // namespace arclet
