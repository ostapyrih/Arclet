// Host tests: a console made of empty interface tables. A test fills the slots it expects
// to be called; an unexpected call is a null-pointer crash, which fails the test.
#pragma once
#include <arclet/system_api.h>

struct FakeSys {
  ArcCoreApi core{};
  ArcDisplayApi display{};
  ArcGfxApi gfx{};
  ArcTextApi text{};
  ArcInputApi input{};
  ArcAudioApi audio{};
  ArcSavesApi saves{};
  ArcMemoryApi memory{};
  ArcResourcesApi resources{};
  ArcSys sys{};
  FakeSys() {
    sys.core = &core; sys.display = &display; sys.gfx = &gfx; sys.text = &text; sys.input = &input;
    sys.audio = &audio; sys.saves = &saves; sys.memory = &memory; sys.resources = &resources;
  }
  FakeSys(const FakeSys &) = delete;
  FakeSys &operator=(const FakeSys &) = delete;
};
