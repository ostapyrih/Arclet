// Render backend (PLAN 2.7): turns what the engine has checked into pixels.
// The engine (gfx.cpp) keeps the game-visible state (camera, clip, palette,
// colour remap, font, text layout) and validates every call; a backend only
// draws. The software backend (render_software.cpp) draws into indexed
// canvases in RAM on ESP32, ESP32-S3 and in the simulator; a board with a GPU
// supplies its own. Portable: no ESP-IDF here.
#pragma once
#include <arclet/system_api.h>
#include <stddef.h>
#include <stdint.h>

namespace arclet::engine {

// A drawing target owned by the backend: the game's canvas or the system
// screen drawn over a paused game.
struct Surface;

// Pixels of a finished frame, valid until that buffer is drawn into again.
struct SurfacePixels {
  const uint8_t *pixels = nullptr;
  int w = 0, h = 0, bpp = 8;
};

class RenderBackend {
 public:
  // An indexed w x h target with 4 or 8 bits per pixel and one or two buffers,
  // cleared to colour 0. allocate/release may be null (the C heap is used).
  // Returns null when there is no memory.
  virtual Surface *createSurface(int w, int h, int bpp, int buffers, void *(*allocate)(size_t),
                                 void (*release)(void *)) = 0;
  virtual void destroySurface(Surface *s) = 0;

  // Every drawing call below goes to the bound surface's back buffer; with no
  // surface bound they do nothing.
  virtual void bind(Surface *s) = 0;
  // Clip in target pixels, x1/y1 exclusive, already inside the target.
  virtual void clip(int x0, int y0, int x1, int y1) = 0;

  // Colours are final palette indices: the engine has applied its remap.
  virtual void clear(uint8_t c) = 0;
  virtual void pixel(int x, int y, uint8_t c) = 0;
  virtual void line(int x0, int y0, int x1, int y1, uint8_t c) = 0;
  virtual void rect(int x, int y, int w, int h, uint8_t c) = 0;
  virtual void fillRect(int x, int y, int w, int h, uint8_t c) = 0;
  virtual void circle(int x, int y, int r, uint8_t c) = 0;
  virtual void fillCircle(int x, int y, int r, uint8_t c) = 0;
  // A checked sprite frame at target position x, y; `remap` maps every
  // opaque source pixel to its palette index.
  virtual void sprite(const ArcSprite &s, uint32_t frame, int x, int y, uint32_t flags,
                      const uint8_t remap[256]) = 0;
  // A w x h RGB565 image at target position x, y. `lut` maps a colour's
  // top 4 bits per channel (r << 8 | g << 4 | b) to a palette index. `keyed`:
  // pixels of ARC_RGB565_KEY are not drawn.
  virtual void rgb565(const uint16_t *pixels, int w, int h, int x, int y, uint32_t flags,
                      const uint8_t lut[4096], bool keyed) = 0;
  // Glyph `index` of a checked font with its top-left corner at x, y.
  virtual void glyph(const ArcFont &f, int index, int x, int y, uint8_t c) = 0;

  // End of frame on the bound surface: finish() hands out the back buffer,
  // flip() then draws into the other one. With keep_image the new back buffer
  // starts as a copy of the finished image, so partial redraws keep working.
  virtual SurfacePixels finish() = 0;
  virtual void flip(bool keep_image) = 0;

 protected:
  ~RenderBackend() = default;
};

// The software backend; it never fails to exist.
RenderBackend &softwareBackend();

}  // namespace arclet::engine
