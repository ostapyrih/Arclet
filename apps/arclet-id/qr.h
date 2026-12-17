// https://arclet.ostapyrih.com/id/ as a QR code: version 2, error correction L, a bit per
// module, the left one highest. os/tests/run_apps.py checks it against the generator.
#pragma once
#include <stdint.h>
constexpr char kSignInUrl[] = "https://arclet.ostapyrih.com/id/";
constexpr int kQrSize = 25;
constexpr uint32_t kQr[kQrSize] = {
    0x1fd257f, 0x1043141, 0x1753b5d, 0x1757f5d, 0x175075d, 0x1041841,
    0x1fd557f, 0x0003300, 0x1e5e79d, 0x06825a2, 0x11ef4b0, 0x1913a6c,
    0x19cbcd7, 0x0889af1, 0x09e5916, 0x10ab7b1, 0x02469ff, 0x0013f15,
    0x1fc1957, 0x1049712, 0x17465f8, 0x17538dc, 0x17526d6, 0x1050cd4,
    0x1fdbc7f,
};
