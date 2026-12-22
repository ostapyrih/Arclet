// 4-channel sound mixer (spec 4.4 "Звук"). Portable.
//  - control(now_ms): note lengths, tone sequences, music rows. Call ~1 kHz
//    (device: esp_timer; simulator: its loop). Runs even without a speaker,
//    so games see the same timing everywhere.
//  - render(): PCM for DAC / I2S / the simulator, for one speaker or two.
//  - channel0(): what a piezo should play (it has one voice).
#pragma once
#include <arclet/system_api.h>
#include <stdint.h>

namespace arclet::engine::mixer {

constexpr int kRate = 22050;

void setPaused(bool on, uint32_t now_ms);  // silence and stop the clock (game paused by the system)
void reset();  // silence everything, forget song/sequence pointers (game exit)
void control(uint32_t now_ms);
// n frames at kRate. channels 2: left and right in turn. channels 1: one speaker, where pan
// means nothing and both sides of a stereo sound are heard together.
void render(int16_t *out, int n, int channels);
void setVolume(uint8_t v);  // system volume 0..15 (0 = muted)

struct Voice { uint32_t hz; uint8_t wave; uint8_t volume; bool on; };
Voice channel0();

// ArcSys
void note(uint32_t ch, uint32_t wave, uint32_t hz, uint32_t volume, uint32_t ms);
void sample(uint32_t ch, const ArcSample *s, uint32_t volume);
void stop(uint32_t ch);
void pan(uint32_t ch, int32_t pan);  // -100 left .. 100 right, for what the game plays there
void musicPlay(const ArcSong *song);
void musicMix(uint32_t volume, int32_t pan);  // 0..15 and -100..100, for all of the music
void musicStop();
bool musicPlaying();
// ArduboyTones-style sequence on channel 0 ({hz, ms} pairs, 0x8000 end, 0x8001 repeat)
void sequence(const uint16_t *seq);
bool channelBusy(uint32_t ch);
// The game's own mix: a ring in the game's memory, added to the channels. One stream;
// 1 or 2 values in a frame, any rate from 4000 to 48000 Hz.
int32_t streamOpen(int16_t *buffer, uint32_t frames, uint32_t rate, uint32_t channels = 1);
uint32_t streamWrite(const int16_t *pcm, uint32_t frames);  // never waits; frames taken
uint32_t streamSpace();
void streamClose();

}  // namespace arclet::engine::mixer
