// Arclet backend for Arduboy2Core.
#include "Arduboy2Core.h"

volatile uint8_t arc_fake_reg;
const uint8_t Arduboy2Core::lcdBootProgram[] = {0};

void Arduboy2Core::idle() { arc_sys->delay_ms(1); }  // AVR sleeps until the next 1 ms tick

uint8_t Arduboy2Core::buttonsState() {
  arc_sys->input_update();
  const uint16_t h = arc_sys->buttons_held();
  uint8_t s = 0;
  if (h & ARC_BTN_UP) s |= UP_BUTTON;
  if (h & ARC_BTN_DOWN) s |= DOWN_BUTTON;
  if (h & ARC_BTN_LEFT) s |= LEFT_BUTTON;
  if (h & ARC_BTN_RIGHT) s |= RIGHT_BUTTON;
  if (h & ARC_BTN_A) s |= A_BUTTON;
  if (h & ARC_BTN_B) s |= B_BUTTON;
  return s;
}

void Arduboy2Core::paintScreen(const uint8_t *image) { arc_sys->present_mono(image); }

void Arduboy2Core::paintScreen(uint8_t image[], bool clear) {
  arc_sys->present_mono(image);  // copies the frame before returning
  if (clear) memset(image, 0, WIDTH * HEIGHT / 8);
}

void Arduboy2Core::blank() {
  static uint8_t zero[WIDTH * HEIGHT / 8];
  arc_sys->present_mono(zero);
}

unsigned long Arduboy2Core::generateRandomSeed() { return arc_sys->random32(); }
