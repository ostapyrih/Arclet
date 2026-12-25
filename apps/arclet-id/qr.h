// https://arcletos.com/id/ as a QR code: version 2, error correction L, a bit per
// module, the left one highest. os/tests/run_apps.py checks it against the generator.
#pragma once
#include <stdint.h>
constexpr char kSignInUrl[] = "https://arcletos.com/id/";
constexpr int kQrSize = 25;
constexpr uint32_t kQr[kQrSize] = {
    0x1fc467f, 0x1048241, 0x175225d, 0x174945d, 0x1749f5d, 0x1047741,
    0x1fd557f, 0x0012c00, 0x1df18c4, 0x0c1b141, 0x1b57077, 0x091dde2,
    0x1f76fcb, 0x03ae1c9, 0x1660967, 0x098ef52, 0x15e99f8, 0x001b11b,
    0x1fd375b, 0x1059d1a, 0x17579f8, 0x174e83c, 0x1750311, 0x105db5a,
    0x1fdbf63,
};
