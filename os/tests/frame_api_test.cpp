// The frame API (PLAN 2.7) through the real engine and software backend:
// image and font numbers, surfaces, tilemap checks, effects and gfx_pick.
#include "engine/api.h"
#include "engine/gfx.h"

#include <cassert>
#include <cstdio>
#include <cstring>

namespace {
using arclet::engine::FrameRef;
FrameRef shown;
uint8_t mono_frame[1024];
uint8_t panel = ARC_PANEL_COLOR;

// A 160x120 canvas, 16 colours, on a 320x240 colour panel; 128x64 on a mono one.
const ArcSys &start() {
  arclet::engine::Platform platform{};
  platform.panel = panel;
  platform.panel_w = panel == ARC_PANEL_COLOR ? 320 : 128;
  platform.panel_h = panel == ARC_PANEL_COLOR ? 240 : 64;
  platform.millis = [] { return 0u; };
  platform.delay_ms = [](uint32_t) {};
  platform.buttons = [] { return uint16_t(0); };
  platform.present_frame = [](const FrameRef &f) { shown = f; };
  platform.present_mono = [](const uint8_t *f) { std::memcpy(mono_frame, f, sizeof mono_frame); };
  arclet::engine::bind(platform);
  arclet::engine::beginGame();
  const ArcSys &api = arclet::engine::sys();
  ArcCanvasRequest want{};
  want.min_w = 128;
  want.min_h = 64;
  want.max_w = 160;
  want.max_h = 120;
  want.formats = 1u << ARC_CANVAS_INDEX4;
  ArcCanvasMode mode{};
  assert(api.display->choose(&want, &mode) == 0 && api.display->open(&mode) == 0);
  return api;
}

uint8_t at(const FrameRef &f, int x, int y) {
  const int stride = f.bpp == 8 ? f.w : (f.w + 1) / 2;
  const uint8_t b = f.pixels[y * stride + (f.bpp == 8 ? x : x / 2)];
  return f.bpp == 8 ? b : (x & 1) ? (b & 15) : (b >> 4);
}

// 4x2, 4 bpp, two frames; colour 0 is transparent.
const uint8_t kArrow[] = {0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef};
const ArcSprite kSprite{4, 2, 4, 0, 2, kArrow};
const uint8_t kCells[] = {0, 1, ARC_NO_COLOR, 1};
}  // namespace

int main() {
  const ArcSys &api = start();

  // Registering the same data gives the same number; bad data is refused.
  const int32_t arrow = api.gfx->image(&kSprite);
  assert(arrow > 0 && api.gfx->image(&kSprite) == arrow);
  const ArcSprite bad{0, 2, 4, 0, 1, kArrow};
  assert(api.gfx->image(&bad) == ARC_GFX_EINVAL && api.gfx->image(nullptr) == ARC_GFX_EINVAL);

  // Draw by number, with the camera, transparency and a flip.
  api.gfx->clear(9);
  api.gfx->camera(10, 0);
  api.gfx->draw(arrow, 0, 20, 5, 0);
  api.gfx->camera(0, 0);
  api.gfx->draw(arrow, 1, 30, 5, ARC_FLIP_X);
  api.gfx->draw(arrow + 1, 0, 0, 0, 0);  // unknown number: nothing
  api.gfx->draw(arrow, 2, 0, 0, 0);      // no such frame: nothing
  api.gfx->end_frame();
  assert(at(shown, 10, 5) == 9 && at(shown, 11, 5) == 1 && at(shown, 13, 6) == 7);  // 0 is transparent
  assert(at(shown, 30, 5) == 11 && at(shown, 33, 5) == 8);                         // flipped frame 1
  assert(at(shown, 0, 0) == 9);

  // A tilemap needs an image whose size matches the map's tiles.
  const ArcTilemap map{2, 2, 4, 2, kCells};
  const ArcTilemap wrong{2, 2, 8, 8, kCells};
  api.gfx->clear(9);
  api.gfx->tilemap(arrow, &wrong, 0, 0);
  api.gfx->end_frame();
  assert(at(shown, 1, 0) == 9);
  api.gfx->clear(9);
  api.gfx->tilemap(arrow, &map, 0, 0);
  api.gfx->end_frame();
  assert(at(shown, 1, 0) == 1 && at(shown, 4, 0) == 8 && at(shown, 1, 2) == 9 && at(shown, 4, 2) == 8);

  // An RGB565 surface lives in the game's memory and maps to the nearest palette colour.
  uint8_t *pixels = nullptr;
  const int32_t surface = api.gfx->surface(3, 2, ARC_PIXELS_RGB565, ARC_NO_COLOR, &pixels);
  assert(surface > 0 && surface != arrow && pixels);
  auto *rgb = reinterpret_cast<uint16_t *>(pixels);
  const uint16_t red = 0xF800, white = 0xFFFF;
  rgb[0] = red;
  rgb[5] = white;
  api.gfx->touch(surface);
  api.gfx->clear(0);
  api.gfx->draw(surface, 0, 50, 50, 0);
  api.gfx->end_frame();
  assert(at(shown, 50, 50) == 8);                               // the default palette's red
  assert(at(shown, 52, 51) == 7);                               // white
  assert(api.gfx->surface(0, 2, ARC_PIXELS_INDEX8, 0, &pixels) == ARC_GFX_EINVAL && !pixels);
  assert(api.gfx->surface(2, 2, 3, 0, &pixels) == ARC_GFX_EINVAL);
  api.gfx->release(surface);
  api.gfx->clear(0);
  api.gfx->draw(surface, 0, 50, 50, 0);  // released: nothing
  api.gfx->end_frame();
  assert(at(shown, 50, 50) == 0);

  // An indexed surface keeps its transparent colour.
  const int32_t paint = api.gfx->surface(2, 1, ARC_PIXELS_INDEX8, 0, &pixels);
  assert(paint > 0);
  pixels[1] = 12;
  api.gfx->clear(3);
  api.gfx->draw(paint, 0, 5, 5, 0);
  api.gfx->end_frame();
  assert(at(shown, 5, 5) == 3 && at(shown, 6, 5) == 12);

  // The table has room for ARC_GFX_IMAGES numbers.
  ArcSprite filled[ARC_GFX_IMAGES];
  int added = 0;
  for (int i = 0; i < ARC_GFX_IMAGES; i++) {
    filled[i] = kSprite;
    if (api.gfx->image(&filled[i]) > 0) added++;
  }
  assert(added == ARC_GFX_IMAGES - 2);  // arrow and paint already hold two
  ArcSprite extra = kSprite;
  assert(api.gfx->image(&extra) == ARC_GFX_EFULL);

  // Fonts are numbers too; the built-in ones are 1..3.
  assert(api.text->font_data(ARC_FONT_SMALL) && api.text->font_data(ARC_FONT_LARGE) && !api.text->font_data(0) &&
         !api.text->font_data(ARC_GFX_FONTS + 1));
  const ArcFont *main_font = api.text->font_data(ARC_FONT_MAIN);
  assert(api.text->font(main_font) == ARC_FONT_MAIN);
  ArcFont copy = *main_font;
  const int32_t own = api.text->font(&copy);
  assert(own > ARC_FONT_LARGE && api.text->font_data(own) == &copy);
  api.text->use(own);
  assert(api.text->width("AB") > 0);

  // Effects: the caps say which ones this board shows.
  ArcGfxInfo info{};
  api.gfx->info(&info);
  assert(info.render == ARC_RENDER_SOFTWARE && info.images == ARC_GFX_IMAGES);
  assert(info.effects == ((1u << ARC_FX_SCANLINES) | (1u << ARC_FX_PIXELATE)));
  assert(api.gfx->effect(ARC_FX_SCANLINES, 128) == 0 && api.gfx->effect(ARC_FX_PIXELATE, 4) == 0);
  assert(api.gfx->effect(9, 1) == ARC_GFX_EUNSUPPORTED);
  api.gfx->clear(7);
  api.gfx->fill_rect(0, 0, 1, 1, 8);
  api.gfx->end_frame();
  assert(shown.scanlines == 128 && shown.pixelate == 4);
  uint16_t row[160];
  arclet::engine::frameRowRgb565(shown, 0, 160, 120, 1, 0, row);
  assert(row[1] == shown.palette[8] && row[4] == shown.palette[7]);  // a 4-pixel block shows its corner
  arclet::engine::frameRowRgb565(shown, 1, 160, 120, 1, 0, row);
  assert(row[4] != shown.palette[7] && row[4] != 0);          // every other row is darkened
  api.gfx->effect(ARC_FX_SCANLINES, 0);
  api.gfx->effect(ARC_FX_PIXELATE, 0);

  // gfx_pick answers from the last shown frame, topmost first, by geometry.
  api.gfx->clear(0);
  api.gfx->tag(1);
  api.gfx->fill_rect(0, 0, 40, 40, 3);
  api.gfx->tag(2);
  api.gfx->fill_circle(60, 20, 5, 4);
  api.gfx->tag(3);
  api.gfx->draw(arrow, 0, 10, 10, 0);
  api.gfx->tag(0);
  api.gfx->fill_rect(100, 100, 10, 10, 5);  // untagged
  assert(api.gfx->pick(11, 10) == 0);       // nothing shown yet
  api.gfx->end_frame();
  assert(api.gfx->pick(11, 10) == 3);       // the arrow's opaque pixel
  assert(api.gfx->pick(10, 10) == 1);       // its transparent pixel shows the rectangle
  assert(api.gfx->pick(60, 24) == 2 && api.gfx->pick(66, 20) == 0);
  assert(api.gfx->pick(105, 105) == 0);
  api.gfx->clear(0);
  api.gfx->end_frame();
  assert(api.gfx->pick(11, 10) == 0);       // the next frame tagged nothing

  // Everything is freed when the game ends; numbers start again.
  arclet::engine::endGame();
  const ArcSys &again = start();
  assert(again.gfx->image(&kSprite) == 1 && !again.text->font_data(own));
  arclet::engine::endGame();

  // Mono shows pixelation but not scanlines.
  panel = ARC_PANEL_MONO;
  const ArcSys &mono = start();
  mono.gfx->info(&info);
  assert(info.effects == (1u << ARC_FX_PIXELATE));
  assert(mono.gfx->effect(ARC_FX_SCANLINES, 100) == ARC_GFX_EUNSUPPORTED);
  assert(mono.gfx->effect(ARC_FX_PIXELATE, 2) == 0);
  mono.gfx->clear(0);
  mono.gfx->pixel(0, 0, 7);
  mono.gfx->end_frame();
  assert((mono_frame[0] & 3) == 3);  // (0, 1) copies (0, 0): rows 0 and 1 of column 0 are bits 0 and 1
  arclet::engine::endGame();
  puts("ok   frame API: image and font numbers, surfaces, tilemap checks, effects, gfx_pick");
}
