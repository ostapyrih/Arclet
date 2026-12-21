// Engine graphics: one indexed-colour canvas, double buffered (spec 2.5, 2.6).
// Portable: no ESP-IDF here, the simulator builds the same code.
#pragma once
#include <arclet/system_api.h>
#include <stddef.h>
#include <stdint.h>

#define ARC_GFX_IMAGES 64  // images and surfaces registered at once (gfx->info().images)

namespace arclet::engine {

// A finished frame handed to the display: read-only until the next present.
struct FrameRef {
  const uint8_t *pixels = nullptr;
  int w = 0, h = 0, bpp = 8;
  const uint16_t *palette = nullptr;   // 256 RGB565 entries
  const uint8_t *mono_levels = nullptr;  // 256 brightness levels 0..16
  bool fit_to_panel = false;  // virtual handset frames can require fractional scaling
  uint8_t scale = 0;          // panel pixels per canvas pixel from the canvas mode; 0 = largest that fits
  uint8_t scanlines = 0;      // ARC_FX_SCANLINES strength, 0 = off (colour panels)
  uint8_t pixelate = 0;       // ARC_FX_PIXELATE block size, 0 = off
};

// Lifecycle (system side)
// A canvas of w x h at 4 or 8 bpp, shown at `scale` (0 = the largest that fits).
int gfxBegin(int w, int h, int bpp, int scale = 0, void *(*allocate)(size_t) = nullptr,
             void (*release)(void *) = nullptr);
int gfxBeginUi(int panel_w, int panel_h, void *(*allocate)(size_t) = nullptr,
               void (*release)(void *) = nullptr);     // indexed canvas at native or half resolution
void gfxShutdown();                                   // frees; called after a game exits
bool gfxActive();
// End of frame, two steps: gfxSwap() returns the finished frame; present it
// (which waits until the display is done with the previous one), then gfxFlip()
// makes the other buffer the drawing target.
FrameRef gfxSwap();
void gfxFlip();

// System screen over a running game (the gamepad dropped): drawing goes to a separate
// 128x64 canvas while the game's stays as it was. Between Begin and End use the drawing
// calls below; End returns the frame, valid until the call after next. Begin returns
// false when there is no memory for it (allocated once, ~10 KB).
bool gfxSystemBegin();
FrameRef gfxSystemEnd();

// Drawing (the gfx interface)
int gfxWidth();
int gfxHeight();
void gfxPalette(uint32_t first, uint32_t count, const uint16_t *rgb565);
void gfxMonoMap(const uint8_t *levels);
void gfxRemap(uint32_t from, uint32_t to);
void gfxCamera(int x, int y);
void gfxClip(int x, int y, int w, int h);
void gfxClear(uint32_t c);
void gfxPixel(int x, int y, uint32_t c);
void gfxLine(int x0, int y0, int x1, int y1, uint32_t c);
void gfxRect(int x, int y, int w, int h, uint32_t c);
void gfxFillRect(int x, int y, int w, int h, uint32_t c);
void gfxCircle(int x, int y, int r, uint32_t c);
void gfxFillCircle(int x, int y, int r, uint32_t c);
// Resources and the frame API (PLAN 2.7)
int32_t gfxImage(const ArcSprite *s);
int32_t gfxSurface(uint32_t w, uint32_t h, uint32_t format, uint32_t transparent, uint8_t **pixels);
void gfxTouch(int32_t image);
void gfxRelease(int32_t image);
void gfxDraw(int32_t image, uint32_t frame, int x, int y, uint32_t flags);
void gfxTilemap(int32_t tiles, const ArcTilemap *m, int x, int y);
int32_t gfxEffect(uint32_t effect, uint32_t strength);
void gfxTag(uint32_t tag);
uint32_t gfxPick(int x, int y);
// How this engine draws on a panel of this kind (ARC_PANEL_*): gfx->info().
void gfxRenderInfo(ArcGfxInfo &info, uint8_t panel);
void gfxSetPanel(uint8_t panel);  // the panel the game's canvas is shown on
// Firmware screens draw sprite data directly, without registering it.
void gfxSprite(const ArcSprite *s, uint32_t frame, int x, int y, uint32_t flags);

// Text
int32_t gfxFont(const ArcFont *f);         // register; returns a handle
const ArcFont *fontData(int32_t font);     // handle -> font, NULL if none
void textFontHandle(int32_t font);         // text->use
const ArcFont *fontBuiltin(uint32_t id);   // ARC_FONT_*, for firmware screens
void textFont(const ArcFont *f);
int textDraw(const char *utf8, int x, int y, uint32_t c, uint32_t align);
int textWidth(const char *utf8);
int textBox(const char *utf8, int x, int y, int w, uint32_t c, uint32_t align);
uint32_t utf8Next(const char *&p);  // decodes one code point, advances p

// Conversions used by displays (run on the display core)
void frameToMono(const FrameRef &f, uint8_t out[1024]);  // canvas up to 128x64, centred -> Arduboy layout, dithered
// One output row of `out_w` RGB565 pixels: the frame scaled by `scale`, centred, border elsewhere.
void frameRowRgb565(const FrameRef &f, int out_y, int out_w, int out_h, int scale, uint16_t border,
                    uint16_t *row);
// The same picture turned for a panel written column by column: `cols` output columns from
// `out_x`, each `out_h` pixels long, one after another in `out`. Up to 16 columns.
void frameColumnsRgb565(const FrameRef &f, int out_x, int cols, int out_w, int out_h, int scale, uint16_t border,
                        uint16_t *out);
void monoColumnsRgb565(const uint8_t *frame, int out_x, int cols, int out_w, int out_h, int scale, uint16_t fg,
                       uint16_t bg, uint16_t border, uint16_t *out);
// Same for a 1 KB Arduboy mono frame with a two-colour theme.
void monoRowRgb565(const uint8_t *frame, int out_y, int out_w, int out_h, int scale, uint16_t fg,
                   uint16_t bg, uint16_t border, uint16_t *row);
// Largest integer scale that fits.
int fitScale(int src_w, int src_h, int out_w, int out_h);
// The scale a display shows a frame at: the canvas mode's, or the largest that fits.
inline int frameScale(const FrameRef &f, int out_w, int out_h) {
  return f.scale && f.w * f.scale <= out_w && f.h * f.scale <= out_h ? f.scale : fitScale(f.w, f.h, out_w, out_h);
}

}  // namespace arclet::engine
