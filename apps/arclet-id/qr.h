// https://id.arcletos.com/ as a QR code: version 2, error correction L, a bit per
// module, the left one highest. os/tests/run_apps.py checks it against the generator.
#pragma once
#include <stdint.h>
constexpr char kSignInUrl[] = "https://id.arcletos.com/";
constexpr int kQrSize = 25;
constexpr uint32_t kQr[kQrSize] = {
    0x1fc4e7f, 0x105cf41, 0x175045d, 0x174975d, 0x175db5d, 0x1055741,
    0x1fd557f, 0x0016600, 0x1a63976, 0x1e8b1c1, 0x0ac30d3, 0x19aff20,
    0x14d6b4b, 0x05ba0ed, 0x10f2835, 0x0b16cd2, 0x1dc11fc, 0x001d719,
    0x1fd3b5b, 0x104551e, 0x174ddfa, 0x175633c, 0x174c835, 0x105f908,
    0x1fdffe3,
};
