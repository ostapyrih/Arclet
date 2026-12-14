#include <arclet/arclet.h>
#include <stdio.h>

// Alternating runs test cooperative exit and an unresponsive game.
extern "C" int game_main(const SystemApi *s) {
  unsigned run = 0;
  arc::kvGet("runs", run);
  ++run;
  if (s->kv_set("runs", &run, sizeof run) != sizeof run) return 2;
  if (s->gfx_begin(s->display_class()==ARC_DISPLAY_MONO ? ARC_GFX_MONO : ARC_GFX_COLOR16)) return 3;
  arc::frameRate(60);
  for (int i=0; i<10; ++i) {
    auto t = s->micros();
    arc::nextFrame();
    auto *p = s->memory_alloc(1024, 0);
    if (!p) return 4;
    arc::clear(0);
    arc::text("Runtime", i, 12, 1);
    arc::endFrame();
    if (i<9) s->memory_free(p);
    char line[64];
    snprintf(line,sizeof line,"probe %u %u %u",run,unsigned(i),unsigned(s->micros()-t));
    s->log(line);
  }
  if (!(run & 1)) for (;;) asm volatile("nop");
  while (!s->should_exit()) s->delay_ms(1);
  return 0;
}
