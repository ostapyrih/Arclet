#pragma once
#include <stddef.h>
#include <stdint.h>

namespace arclet::diagnostics {
bool command(int c);  // P: profile on, O: profile off, S: capture one frame
void pollProfile();   // emit live samples even if no frame was rendered
bool profiling();
uint32_t profileSession();  // zero while off, changes on every start
void frameRendered(uint32_t start_us);
void gameDelay(uint32_t ms);  // the game task waits here; the rest of its time is work
// What the running game uses, read next to each report. Null when no game runs.
struct GameUse {
  uint32_t stack_free, heap_used, heap_peak, heap_limit;
};
void watchGame(GameUse (*use)());
bool beginCapture(int w, int h, const char *format);
void captureBytes(const uint8_t *bytes, size_t size);
void endCapture();
}
