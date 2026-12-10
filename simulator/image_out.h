// PNG and WAV writers for the simulator (PNG uses the system zlib).
#pragma once
#include <stdint.h>
#include <string>
#include <vector>

namespace sim {
bool writePng(const std::string &path, int w, int h, const std::vector<uint16_t> &rgb565);
bool writeWav(const std::string &path, const std::vector<int16_t> &pcm, int rate);
}
