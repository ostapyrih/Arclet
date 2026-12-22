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
  mixer::render(out, 60, 1);
  for (int i = 0; i < 60; i++) assert(out[i] == i * 100);
  assert(mixer::streamSpace() == 60);
  assert(mixer::streamWrite(pcm, 50) == 50);  // wraps round the end
  mixer::render(out, 40, 1);
  for (int i = 0; i < 20; i++) assert(out[i] == (60 + i) * 100 && out[20 + i] == i * 100);
  mixer::render(out, 64, 1);
  for (int i = 0; i < 50; i++) assert(out[i] == i * 100);
  for (int i = 50; i < 64; i++) assert(out[i] == 0);  // empty is silent
  assert(mixer::streamSpace() == 100);

  // Half the output rate: every sample lasts two, with one interpolated between.
  assert(mixer::streamOpen(ring, 100, 11025) == 0);
  assert(mixer::streamWrite(pcm, 10) == 10);
  mixer::render(out, 18, 1);
  for (int i = 0; i < 18; i++) assert(abs(out[i] - i * 50) <= 1);
  // Twice the rate: every second sample.
  assert(mixer::streamOpen(ring, 100, 44100) == 0);
  assert(mixer::streamWrite(pcm, 80) == 80);
  mixer::render(out, 40, 1);
  for (int i = 0; i < 40; i++) assert(out[i] == i * 200);
  assert(mixer::streamSpace() == 100);

  // Volume, and a pause that keeps the queue.
  assert(mixer::streamOpen(ring, 100, 22050) == 0);
  for (auto &p : pcm) p = 15000;
  assert(mixer::streamWrite(pcm, 100) == 100);
  mixer::setVolume(5);
  mixer::render(out, 1, 1);
  assert(out[0] == 5000);
  mixer::setVolume(15);
  mixer::setPaused(true, 0);
  mixer::render(out, 8, 1);
  assert(out[0] == 0 && mixer::streamSpace() == 1);
  mixer::setPaused(false, 0);
  mixer::reset();  // the game's memory is gone
  mixer::render(out, 8, 1);
  assert(out[0] == 0 && mixer::streamSpace() == 0 && mixer::streamWrite(pcm, 1) == 0);
  // Two speakers. One value or two in a frame of the stream; pan of the channels.
  int16_t two[256];
  for (int i = 0; i < 100; i++) pcm[i] = int16_t(i * 100);
  assert(mixer::streamOpen(ring, 50, 22050, 2) == 0);
  assert(mixer::streamWrite(pcm, 80) == 50 && mixer::streamSpace() == 0);
  mixer::render(two, 30, 2);
  for (int i = 0; i < 60; i++) assert(two[i] == i * 100);
  assert(mixer::streamSpace() == 30 && mixer::streamWrite(pcm, 30) == 30);  // wraps
  mixer::render(two, 25, 2);
  for (int i = 0; i < 40; i++) assert(two[i] == (60 + i) * 100);
  for (int i = 0; i < 10; i++) assert(two[40 + i] == i * 100);
  mixer::render(out, 1, 1);  // one speaker hears both sides
  assert(out[0] == (10 * 100 + 11 * 100) / 2);
  assert(mixer::streamOpen(ring, 100, 22050) == 0 && mixer::streamWrite(pcm, 10) == 10);
  mixer::render(two, 10, 2);
  for (int i = 0; i < 10; i++) assert(two[2 * i] == i * 100 && two[2 * i + 1] == i * 100);
  mixer::streamClose();

  auto loudest = [&](int side) {
    int top = 0;
    for (int i = side; i < 256; i += 2) top = two[i] > top ? two[i] : top;
    return top;
  };
  auto heard = [&](int32_t pan) {
    mixer::pan(1, pan);
    mixer::note(1, ARC_WAVE_SQUARE, 1000, 15, 0);
    mixer::render(two, 128, 2);
  };
  heard(0);
  const int full = loudest(0);
  assert(full && loudest(1) == full);
  heard(-100);
  assert(loudest(0) == full && loudest(1) == 0);
  heard(300);  // no further than the right side
  assert(loudest(0) == 0 && loudest(1) == full);
  heard(50);
  assert(loudest(0) == full / 2 && loudest(1) == full);
  mixer::render(out, 64, 1);
  int top = 0;
  for (int16_t v : out) top = v > top ? v : top;
  assert(top == full);  // one speaker plays it as loud as ever
  // Music has a volume and a pan of its own; the pan of a channel does not touch it.
  static const uint8_t cells[] = {69, 0xF0};
  static const ArcSong song = {1, 1, 1000, 1, 0, cells, nullptr};
  mixer::reset();
  mixer::pan(0, 100);
  mixer::musicPlay(&song);
  mixer::control(1);
  mixer::musicMix(15, 0);
  mixer::render(two, 128, 2);
  assert(loudest(0) == full && loudest(1) == full);
  mixer::musicMix(5, -100);
  mixer::render(two, 128, 2);
  assert(loudest(0) == full / 3 && loudest(1) == 0);
  mixer::reset();
#ifdef ARC_AUDIO_STEREO
  static const int8_t sides[] = {100, -50, 100, -50};
  static const ArcSample wide = {sides, 2, 22050, 1, 2};
  mixer::stop(1);
  mixer::sample(2, &wide, 15);
  mixer::render(two, 8, 2);
  for (int i = 0; i < 8; i++) assert(two[2 * i] == 6000 && two[2 * i + 1] == -3000);
  mixer::render(out, 8, 1);
  for (int i = 0; i < 8; i++) assert(out[i] == 1500);
  mixer::stop(2);
#endif
  mixer::pan(1, -100);
  mixer::reset();
  mixer::note(1, ARC_WAVE_SQUARE, 1000, 15, 0);
  mixer::render(two, 128, 2);
  assert(loudest(0) == full && loudest(1) == full);  // the next game starts in the centre
  puts("mixer: the game's PCM stream, pan and stereo work");
}
