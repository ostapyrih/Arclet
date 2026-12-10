// Bounce: the first Arclet module. Exists to exercise the loader, not to be fun:
// code in IRAM, rodata/data/bss in DRAM, pointers in data (function and string
// tables), integer division from libgcc, and a clean exit on HOME.
#include <arclet/system_api.h>

namespace {

constexpr int W = 128, H = 64;
uint8_t frame[W * H / 8];  // bss

const SystemApi *sys;

void clear() {
  for (unsigned i = 0; i < sizeof(frame); i++) frame[i] = 0;
}

void pixel(int x, int y) {
  if (x < 0 || y < 0 || x >= W || y >= H) return;
  frame[(y >> 3) * W + x] |= 1 << (y & 7);
}

void rect(int x, int y, int w, int h) {
  for (int i = x; i < x + w; i++) { pixel(i, y); pixel(i, y + h - 1); }
  for (int j = y; j < y + h; j++) { pixel(x, j); pixel(x + w - 1, j); }
}

// 8x8 ball sprite (rodata, read byte by byte: must live in DRAM, not IRAM).
const uint8_t kBall[8] = {0x3C, 0x7E, 0xFF, 0xFF, 0xFF, 0xFF, 0x7E, 0x3C};

void sprite(int x, int y, const uint8_t *rows) {
  for (int j = 0; j < 8; j++)
    for (int i = 0; i < 8; i++)
      if (rows[j] & (0x80 >> i)) pixel(x + i, y + j);
}

// 3x5 digits, packed as 15 bits per glyph.
const uint16_t kDigits[10] = {0x7B6F, 0x2492, 0x73E7, 0x73CF, 0x5BC9, 0x79CF, 0x79EF, 0x7249, 0x7BEF, 0x7BCF};

void number(int x, int y, unsigned n) {
  char buf[10];
  int len = 0;
  do { buf[len++] = char(n % 10); n /= 10; } while (n && len < 10);  // libgcc __udivsi3
  for (int k = len - 1; k >= 0; k--, x += 4) {
    const uint16_t g = kDigits[int(buf[k])];
    for (int b = 0; b < 15; b++)
      if (g & (0x4000 >> b)) pixel(x + b % 3, y + b / 3);
  }
}

// Pointers stored in data: the packer must relocate these.
struct Mode { const char *name; int speed; void (*draw)(int, int); };
void drawBall(int x, int y) { sprite(x, y, kBall); }
void drawBox(int x, int y) { rect(x, y, 8, 8); }
Mode kModes[] = {{"ball", 1, drawBall}, {"box", 2, drawBox}};

int x = 20, y = 10, dx = 1, dy = 1;  // data
unsigned bounces;                     // bss

}  // namespace

extern "C" int game_main(const SystemApi *s) {  // called by __arc_entry (sdk/runtime/crt.cpp)
  sys = s;
  sys->log("bounce: hello from IRAM");
  sys->log(kModes[0].name);
  unsigned mode = 0;

  while (!sys->should_exit()) {
    sys->input_update();
    const uint16_t held = sys->buttons_held();
    if (sys->buttons_pressed() & ARC_BTN_A) mode ^= 1;
    if (held & ARC_BTN_LEFT) dx = -1;
    if (held & ARC_BTN_RIGHT) dx = 1;
    if (held & ARC_BTN_UP) dy = -1;
    if (held & ARC_BTN_DOWN) dy = 1;

    const Mode &m = kModes[mode];
    x += dx * m.speed;
    y += dy * m.speed;
    if (x <= 1 || x >= W - 9) { dx = -dx; bounces++; }
    if (y <= 1 || y >= H - 9) { dy = -dy; bounces++; }

    clear();
    rect(0, 0, W, H);
    m.draw(x, y);
    number(4, 4, bounces);
    sys->present_mono(frame);
  }
  sys->log("bounce: bye");
  return int(bounces);
}
