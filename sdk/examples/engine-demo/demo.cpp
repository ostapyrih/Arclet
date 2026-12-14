// Engine API demo: runs in colour (160x120) or, on a mono display, in the
// 128x64 mono mode with dithering. Shows primitives, a sprite with flipping,
// a scrolling tilemap, Ukrainian text, sound, music and a saved counter.
#include <arclet/arclet.h>
#include <stdio.h>

// 8x8 4-bit sprite, two frames (palette indexes, 0 = transparent).
static const uint8_t kHeroData[] = {
    0x00, 0x77, 0x77, 0x00,  0x07, 0x77, 0x77, 0x70,  0x07, 0x07, 0x70, 0x70,  0x07, 0x77, 0x77, 0x70,
    0x00, 0x7C, 0xC7, 0x00,  0x0C, 0xCC, 0xCC, 0xC0,  0x00, 0xC0, 0x0C, 0x00,  0x0C, 0xC0, 0x0C, 0xC0,
    0x00, 0x77, 0x77, 0x00,  0x07, 0x77, 0x77, 0x70,  0x07, 0x07, 0x70, 0x70,  0x07, 0x77, 0x77, 0x70,
    0x00, 0x7C, 0xC7, 0x00,  0x0C, 0xCC, 0xCC, 0xC0,  0x0C, 0xC0, 0x0C, 0x00,  0x00, 0x00, 0x0C, 0xC0,
};
static const ArcSprite kHero = {8, 8, 4, 0, 2, kHeroData};

// Two 8x8 tiles: brick and grass.
static const uint8_t kTileData[] = {
    0x44, 0x44, 0x44, 0x45,  0x44, 0x44, 0x44, 0x45,  0x55, 0x55, 0x55, 0x55,  0x44, 0x54, 0x44, 0x44,
    0x44, 0x54, 0x44, 0x44,  0x55, 0x55, 0x55, 0x55,  0x44, 0x44, 0x44, 0x45,  0x44, 0x44, 0x44, 0x45,
    0x0B, 0x00, 0xB0, 0x0B,  0xB3, 0xB0, 0x3B, 0x03,  0x33, 0x33, 0x33, 0x33,  0x33, 0x33, 0x33, 0x33,
    0x33, 0x33, 0x33, 0x33,  0x33, 0x33, 0x33, 0x33,  0x33, 0x33, 0x33, 0x33,  0x33, 0x33, 0x33, 0x33,
};
static const ArcSprite kTiles = {8, 8, 4, ARC_NO_COLOR, 2, kTileData};
static uint8_t kMap[40 * 2];
static const ArcTilemap kGround = {&kTiles, 40, 2, kMap};

// A short tune: C E G C' on square, bass on triangle (rows of {note, vol<<4|wave}).
#define N(n, v, w) n, (v << 4 | w)
static const uint8_t kSongCells[] = {
    N(60, 10, 0), N(48, 12, 1),  N(64, 10, 0), N(0, 0, 0),  N(67, 10, 0), N(55, 12, 1),  N(72, 10, 0), N(0, 0, 0),
    N(67, 10, 0), N(48, 12, 1),  N(64, 10, 0), N(0, 0, 0),  N(1, 0, 0), N(1, 0, 0),      N(0, 0, 0), N(0, 0, 0),
};
static const ArcSong kSong = {2, 1, 180, 8, 0, kSongCells, nullptr};

static const char *const kText[] = {
    "Hello, Arclet!", "A: sound  B: music",  // English
    "Привіт, Arclet!", "A: звук  B: музика",  // Українська
};
static const ArcStrings kStrings = {2, kText};

extern "C" int game_main(const SystemApi *sys) {
  const bool mono = sys->display_class() == ARC_DISPLAY_MONO;
  if (sys->gfx_begin(mono ? ARC_GFX_MONO : ARC_GFX_COLOR16) != 0) return -1;
  for (int i = 0; i < 40; i++) { kMap[i] = 0; kMap[40 + i] = 1; }
  if (mono) {
    // Mono look chosen by hand (0 black .. 16 white) instead of luminance:
    // bricks solid with black mortar, grass half-tone, red ball solid.
    static const uint8_t kMono[16] = {0, 0, 8, 4, 16, 0, 16, 16, 16, 16, 16, 8, 8, 8, 16, 16};
    sys->gfx_mono_map(kMono);
  }
  const int W = arc::width(), H = arc::height();
  arc::frameRate(30);
  sys->set_repeat(300, 80);

  uint32_t launches = 0;
  arc::saveRead("launches", launches);
  launches++;
  arc::saveWrite("launches", launches);

  int x = 20, scroll = 0;
  bool flip = false, music = false;
  uint32_t worst_ms = 0;
  while (arc::running()) {
    const uint32_t dt = arc::nextFrame();
    if (sys->frame_count() > 30 && dt > worst_ms) worst_ms = dt;
    if (arc::held(ARC_BTN_LEFT)) { x--; flip = true; }
    if (arc::held(ARC_BTN_RIGHT)) { x++; flip = false; }
    if (arc::pressed(ARC_BTN_A)) arc::note(1, ARC_WAVE_SQUARE, 880, 12, 80);
    if (arc::pressed(ARC_BTN_B)) {
      music = !music;
      if (music) arc::music(kSong); else sys->music_stop();
    }
    scroll++;

    arc::clear(mono ? 0 : 1);  // dark blue dithers into noise on mono: use black there
    // dither test: 16 bars, one per palette colour
    if (!mono)  // palette test strip: meaningless on a 1-bit screen
      for (int i = 0; i < 16; i++) arc::fillRect(i * W / 16, 0, W / 16 + 1, 6, i);
    arc::font(ARC_FONT_MAIN);
    arc::text(arc::tr(kStrings, 0), W / 2, 9, 7, ARC_ALIGN_CENTER);
    arc::font(ARC_FONT_SMALL);
    arc::text(arc::tr(kStrings, 1), W / 2, 19, mono ? 7 : 6, ARC_ALIGN_CENTER);  // mid colours dither on mono
    arc::circle(W - 14, 34, 8, 10);
    arc::fillCircle(14, 34, 6, 8);
    char buf[24];
    snprintf(buf, sizeof buf, "run #%u", unsigned(launches));
    arc::text(buf, W / 2, 30, 7, ARC_ALIGN_CENTER);
    arc::camera(scroll % 8, 0);
    arc::tilemap(kGround, 0, H - 16);
    arc::camera(0, 0);
    arc::sprite(kHero, (scroll / 8) & 1, x, H - 24, flip ? ARC_FLIP_X : 0);
    arc::endFrame();

    if (sys->frame_count() % 150 == 0) {
      char m[40];
      snprintf(m, sizeof m, "worst frame %u ms", unsigned(worst_ms));
      sys->log(m);
    }
  }
  return int(launches);
}
