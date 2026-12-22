// The game's own PCM stream in the mixer: queue, wrap, rate, volume, pause and reset.
#include "engine/mixer.h"

#undef NDEBUG
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

using namespace arclet::engine;

int main() {
  int16_t ring[100], pcm[100], out[64];
  assert(mixer::streamOpen(nullptr, 100, 22050) == -1);
  assert(mixer::streamOpen(ring, 100, 3999) == -1);
  assert(mixer::streamOpen(ring, 100, 48001) == -1);
  assert(mixer::streamWrite(pcm, 10) == 0 && mixer::streamSpace() == 0);

  assert(mixer::streamOpen(ring, 100, 22050) == 0);
  for (int i = 0; i < 100; i++) pcm[i] = int16_t(i * 100);
  assert(mixer::streamWrite(pcm, 80) == 80 && mixer::streamSpace() == 20);
  assert(mixer::streamWrite(pcm, 80) == 20 && mixer::streamSpace() == 0);
  mixer::render(out, 60);
  for (int i = 0; i < 60; i++) assert(out[i] == i * 100);
  assert(mixer::streamSpace() == 60);
  assert(mixer::streamWrite(pcm, 50) == 50);  // wraps round the end
  mixer::render(out, 40);
  for (int i = 0; i < 20; i++) assert(out[i] == (60 + i) * 100 && out[20 + i] == i * 100);
  mixer::render(out, 64);
  for (int i = 0; i < 50; i++) assert(out[i] == i * 100);
  for (int i = 50; i < 64; i++) assert(out[i] == 0);  // empty is silent
  assert(mixer::streamSpace() == 100);

  // Half the output rate: every sample lasts two, with one interpolated between.
  assert(mixer::streamOpen(ring, 100, 11025) == 0);
  assert(mixer::streamWrite(pcm, 10) == 10);
  mixer::render(out, 18);
  for (int i = 0; i < 18; i++) assert(abs(out[i] - i * 50) <= 1);
  // Twice the rate: every second sample.
  assert(mixer::streamOpen(ring, 100, 44100) == 0);
  assert(mixer::streamWrite(pcm, 80) == 80);
  mixer::render(out, 40);
  for (int i = 0; i < 40; i++) assert(out[i] == i * 200);
  assert(mixer::streamSpace() == 100);

  // Volume, and a pause that keeps the queue.
  assert(mixer::streamOpen(ring, 100, 22050) == 0);
  for (auto &p : pcm) p = 15000;
  assert(mixer::streamWrite(pcm, 100) == 100);
  mixer::setVolume(5);
  mixer::render(out, 1);
  assert(out[0] == 5000);
  mixer::setVolume(15);
  mixer::setPaused(true, 0);
  mixer::render(out, 8);
  assert(out[0] == 0 && mixer::streamSpace() == 1);
  mixer::setPaused(false, 0);
  mixer::reset();  // the game's memory is gone
  mixer::render(out, 8);
  assert(out[0] == 0 && mixer::streamSpace() == 0 && mixer::streamWrite(pcm, 1) == 0);
  puts("mixer: the game's PCM stream works");
}
