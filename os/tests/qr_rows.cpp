// Prints the rows of the sign-in page's QR code, for apps/arclet-id/qr.h.
#include <stdio.h>
#include "third_party/qrcodegen/qrcodegen.h"
int main(int, char **argv) {
  uint8_t qr[qrcodegen_BUFFER_LEN_FOR_VERSION(2)], work[sizeof qr];
  if (!qrcodegen_encodeText(argv[1], work, qr, qrcodegen_Ecc_LOW, 1, 2, qrcodegen_Mask_AUTO, false)) return 1;
  for (int y = 0; y < qrcodegen_getSize(qr); y++) {
    unsigned row = 0;
    for (int x = 0; x < qrcodegen_getSize(qr); x++) row = row << 1 | qrcodegen_getModule(qr, x, y);
    printf("0x%07x\n", row);
  }
}
