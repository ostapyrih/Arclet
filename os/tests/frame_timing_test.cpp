#include "engine/api.h"
#include <cassert>
#include <cstdio>
#include <cstring>

namespace {
uint32_t now = 0;
uint16_t held = 0;
uint32_t reads = 0;
int language = ARC_LANG_EN;

const ArcSys &start(uint32_t time, uint32_t fps) {
  now = time;
  held = 0;
  reads = 0;
  arclet::engine::Platform platform{};
  platform.millis = [] { return now; };
  platform.language = [] { return language; };
  platform.delay_ms = [](uint32_t delay) { now += delay; };
  platform.buttons = [] { ++reads; return held; };
  arclet::engine::bind(platform);
  arclet::engine::beginGame();
  const ArcSys &api = arclet::engine::sys();
  api.core->set_frame_rate(fps);
  return api;
}

void steady(uint32_t time, uint32_t fps) {
  const ArcSys &api = start(time, fps);
  uint32_t elapsed = 0;
  for (uint32_t i = 0; i < fps; ++i) {
    held = i & 1 ? ARC_BTN_A : 0;
    const uint32_t dt = api.core->next_frame();
    assert(dt == 1000 / fps || dt == 1000 / fps + 1);
    assert(api.input->held() == held && api.input->pressed() == held);
    assert(api.input->released() == (i && !held ? ARC_BTN_A : 0));
    elapsed += dt;
  }
  assert(elapsed == 1000 && now - time == 1000);
  assert(api.core->frame_count() == fps && reads == fps);
}
}  // namespace

int main() {
  const ArcSys &translated = start(0, 30);
  const char *const texts[] = {"English", "fallback", "Українська", nullptr};
  const ArcStrings legacy{2, texts};
  language = ARC_LANG_UK;
  assert(!std::strcmp(translated.text->tr(&legacy, 0), "Українська"));
  assert(!std::strcmp(translated.text->tr(&legacy, 1), "fallback"));
  language = 42;  // A new system locale, not a row in this frozen legacy asset.
  assert(!std::strcmp(translated.text->tr(&legacy, 0), "English"));
  assert(!std::strcmp(translated.text->tr(&legacy, 2), ""));
  language = ARC_LANG_EN;

  steady(0, 30);
  steady(0, 60);
  steady(UINT32_MAX - 20, 30);

  const ArcSys &api = start(0, 30);
  uint32_t elapsed = api.core->next_frame();
  for (int i = 0; i < 19; ++i) {
    now += 40;
    elapsed += api.core->next_frame();
  }
  std::printf("late 30 FPS: clock=%u, next_frame=%u\n", unsigned(now), unsigned(elapsed));
  std::fflush(stdout);
  assert(elapsed == 793 && now == 793); // Before the fix returned 1087 ms.

  start(0, 30);
  assert(api.core->next_frame() == 33);
  now += 40;
  assert(api.core->next_frame() == 40 && now == 73);
  // A small overrun still returns to the original cadence, not 30 Hz from 73 ms.
  assert(api.core->next_frame() == 27 && now == 100);
  now += 5000;
  assert(api.core->next_frame() == 5000 && now == 5100);
  // A long pause rebases deadlines: the next call waits a whole period.
  assert(api.core->next_frame() == 34 && now == 5134);

  start(200, 30);
  now += 5000;  // Loading before the first frame keeps the documented nominal dt.
  assert(api.core->next_frame() == 33 && now == 5200);
  api.core->set_frame_rate(60);
  assert(api.core->next_frame() == 17 && now == 5217);
  api.core->exit_to_launcher();
  assert(api.core->next_frame() == 0 && now == 5217 && api.core->should_exit());
}
