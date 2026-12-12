// MIDP on the console: the host side of com.arclet.midp.Host and Raster (natives.cpp).
// Pixels are 8-bit RGB332 everywhere; the host turns a presented frame into what its
// display shows (dithered mono, or colour).
#pragma once
#include <stdint.h>

#include <vector>

#include <arclet/system_api.h>

#include "vm/program.h"

namespace arclet::j2me {

struct MidpHost {
  int width = 128, height = 64;
  bool color = false;
  // Gravity Defied draws its menus over a live race and centres phone-sized splash art.
  bool contrast_labels = false;
  bool dark_backdrop_frame = false;
  uint32_t logo_asset = 0, splash_asset = 0, menu_tile_asset = 0;
  void configureDisplay(const Program &program);
  const ArcFont *(*font)(int size) = nullptr;  // 0 small, 1 medium, 2 large
  // Next button change: 0 = none, else (1 pressed / 2 released) << 16 | ARC_BTN_* bit index.
  int (*next_event)() = nullptr;
  uint32_t (*buttons)() = nullptr;  // held now
  bool (*should_exit)() = nullptr;
  void (*present)(const uint8_t *rgb332, int w, int h, bool invert_mono) = nullptr;
  void (*vibrate)(int ms) = nullptr;
  uint32_t rms_capacity = 0;
  int32_t (*rms_load)(void *data, uint32_t size) = nullptr;
  int32_t (*rms_store)(const void *data, uint32_t size) = nullptr;
};

const std::vector<NativeEntry> &midpNatives();

// RGB332 -> 0xRRGGBB, and -> brightness 0..16 for mono displays.
uint32_t rgb332ToRgb(uint8_t p);
uint8_t rgb332Level(uint8_t p);
// 128x64 frame -> the mono display's 1024-byte layout (pages of 8 rows), ordered dither.
void rgb332ToMono(const uint8_t *px, int w, int h, uint8_t out[1024], bool invert = false);

// PNG -> RGB332 (+ 0/1 alpha mask). png.cpp
// Cooked PNG resources: width and height as little-endian u16, one byte for alpha
// presence, RGB332 pixels, and (if present) a byte per pixel of alpha.
constexpr char kPngResourcePrefix[] = "\001png/";
constexpr uint32_t kPngResourceHeader = 5;
bool pngInfo(const uint8_t *data, uint32_t len, int *w, int *h, bool *transparent);
bool pngDecode(const uint8_t *data, uint32_t len, uint8_t *px, uint8_t *alpha);

}  // namespace arclet::j2me
