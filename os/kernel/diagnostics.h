#pragma once
#include <stddef.h>
#include <stdint.h>

namespace arclet::diagnostics {
bool command(int c);  // P: start/finish profile, S: capture the next displayed frame
bool beginCapture(int w, int h, const char *format);
void captureBytes(const uint8_t *bytes, size_t size);
void endCapture();
}
