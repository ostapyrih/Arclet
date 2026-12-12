#pragma once
#include <stddef.h>
#include <stdint.h>

namespace arclet::diagnostics {
bool command(int c);  // P: profile on, O: profile off, S: capture one frame
void pollProfile();   // emit live samples even if no frame was rendered
bool profiling();
uint32_t profileSession();  // zero while off, changes on every start
void frameRendered(uint32_t start_us);
bool beginCapture(int w, int h, const char *format);
void captureBytes(const uint8_t *bytes, size_t size);
void endCapture();
}
