#include "ArduboyTones.h"

static bool (*g_out_enable)() = nullptr;
// tone(f1, d1, f2, d2...) builds a short sequence; two buffers so a new call
// never rewrites the one the system is still reading.
static uint16_t g_buf[2][7];
static uint8_t g_cur = 0;

static bool enabled() { return !g_out_enable || g_out_enable(); }

ArduboyTones::ArduboyTones(bool (*outEnable)()) { g_out_enable = outEnable; }

static void playBuf(uint8_t pairs, const uint16_t *src) {
  if (!enabled()) return arc_sys->tone_stop();
  g_cur ^= 1;
  uint16_t *b = g_buf[g_cur];
  for (uint8_t i = 0; i < pairs * 2; i++) b[i] = src[i];
  b[pairs * 2] = TONES_END;
  arc_sys->tone_sequence(b);
}

void ArduboyTones::tone(uint16_t freq, uint16_t dur) {
  const uint16_t s[] = {freq, dur};
  playBuf(1, s);
}
void ArduboyTones::tone(uint16_t f1, uint16_t d1, uint16_t f2, uint16_t d2) {
  const uint16_t s[] = {f1, d1, f2, d2};
  playBuf(2, s);
}
void ArduboyTones::tone(uint16_t f1, uint16_t d1, uint16_t f2, uint16_t d2, uint16_t f3, uint16_t d3) {
  const uint16_t s[] = {f1, d1, f2, d2, f3, d3};
  playBuf(3, s);
}
void ArduboyTones::tones(const uint16_t *t) {
  if (enabled()) arc_sys->tone_sequence(t);
  else arc_sys->tone_stop();
}
void ArduboyTones::tonesInRAM(uint16_t *t) { tones(t); }
void ArduboyTones::noTone() { arc_sys->tone_stop(); }
void ArduboyTones::volumeMode(uint8_t) {}
bool ArduboyTones::playing() { return arc_sys->tone_playing(); }
