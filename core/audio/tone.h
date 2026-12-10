// Tone output, phase 1 of audio (spec 2.x "Звук"): one square-wave voice on a
// piezo through LEDC. The 4-channel mixer (DAC / I2S) comes later and keeps
// this interface for piezo boards.
#pragma once
#include <stdint.h>

#include "hal/profile.h"

namespace arclet::audio {

// Sequence format (same as ArduboyTones): pairs of {frequency Hz, duration ms},
// ending with kSeqEnd or kSeqRepeat. Bit 15 of a frequency = high volume.
constexpr uint16_t kSeqEnd = 0x8000;
constexpr uint16_t kSeqRepeat = 0x8001;
constexpr uint16_t kHighVolume = 0x8000;

bool begin(const HardwareProfile &hw);

// Play `hz` for `ms` milliseconds (0 = until stopped); hz 0 = silence.
void tone(uint32_t hz, uint32_t ms);
// Play a sequence. It is read while playing: it must stay valid until it ends
// or stop() is called (the runner stops audio before unloading a game).
void play(const uint16_t *seq);
void stop();
bool playing();

void setMuted(bool muted);  // system setting; games keep their timing

}  // namespace arclet::audio
