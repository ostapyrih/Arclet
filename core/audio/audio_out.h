// Sound output: drives the portable mixer (core/engine/mixer) and sends it to
// whatever the board has (profile AudioOutput). Games never see the hardware.
//   NONE          mixer timing still runs (1 kHz control), nothing is heard
//   PIEZO_LEDC    channel 0 as a square wave on one pin
//   DAC_INTERNAL  all channels, 8-bit DAC, 22 kHz
//   I2S           all channels, 16-bit I2S amplifier, 22 kHz
#pragma once
#include "hal/profile.h"

namespace arclet::audio {
bool begin(const HardwareProfile &hw);
void setVolume(uint8_t v);  // 0..15, system setting
const char *outputName();
}
