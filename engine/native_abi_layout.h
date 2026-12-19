#pragma once
#include <arclet/arc_format.h>
#include <arclet/system_api.h>
#include <cstddef>
#include <type_traits>

// Native ABI 0.3 layout, checked in as independent assertions so a
// header change cannot move a slot or resize a payload by accident. Until 1.0
// a new minor rewrites this file (python3 os/tools/abi_layout.py); games are rebuilt.
namespace arclet::engine::abi_layout {
constexpr std::size_t kPtr = sizeof(void (*)());
static_assert(kPtr == 4 || kPtr == 8);
static_assert(sizeof(size_t) == kPtr);
static_assert(offsetof(SystemApi, abi_major) == 0 && offsetof(SystemApi, abi_minor) == 2);
static_assert(std::is_same_v<decltype(SystemApi::abi_major), uint16_t>);
static_assert(std::is_same_v<decltype(SystemApi::abi_minor), uint16_t>);
static_assert(alignof(SystemApi) == kPtr);
static_assert(sizeof(SystemApi) == 104 * kPtr);
#define ARCLET_ABI_SLOT(slot, index, return_type, ...)                                   \
  static_assert(offsetof(SystemApi, slot) == ((index) + 1) * kPtr, "ABI offset: " #slot); \
  static_assert(std::is_same_v<decltype(SystemApi::slot), return_type (*) __VA_ARGS__>,  \
                "ABI signature: " #slot);
ARCLET_ABI_SLOT(millis, 0, uint32_t, (void))
ARCLET_ABI_SLOT(delay_ms, 1, void, (uint32_t ms))
ARCLET_ABI_SLOT(input_update, 2, void, (void))
ARCLET_ABI_SLOT(buttons_held, 3, uint16_t, (void))
ARCLET_ABI_SLOT(buttons_pressed, 4, uint16_t, (void))
ARCLET_ABI_SLOT(present_mono, 5, void, (const uint8_t *frame))
ARCLET_ABI_SLOT(should_exit, 6, int, (void))
ARCLET_ABI_SLOT(log, 7, void, (const char *msg))
ARCLET_ABI_SLOT(micros, 8, uint32_t, (void))
ARCLET_ABI_SLOT(random32, 9, uint32_t, (void))
ARCLET_ABI_SLOT(tone, 10, void, (uint32_t hz, uint32_t ms))
ARCLET_ABI_SLOT(tone_sequence, 11, void, (const uint16_t *seq))
ARCLET_ABI_SLOT(tone_stop, 12, void, (void))
ARCLET_ABI_SLOT(tone_playing, 13, int, (void))
ARCLET_ABI_SLOT(system_version, 14, const char *, (void))
ARCLET_ABI_SLOT(display_class, 15, uint32_t, (void))
ARCLET_ABI_SLOT(battery_percent, 16, int, (void))
ARCLET_ABI_SLOT(rumble, 17, void, (uint32_t ms))
ARCLET_ABI_SLOT(exit_to_launcher, 18, void, (void))
ARCLET_ABI_SLOT(poll_event, 19, int, (void))
ARCLET_ABI_SLOT(language, 20, int, (void))
ARCLET_ABI_SLOT(set_frame_rate, 21, void, (uint32_t fps))
ARCLET_ABI_SLOT(next_frame, 22, uint32_t, (void))
ARCLET_ABI_SLOT(frame_count, 23, uint32_t, (void))
ARCLET_ABI_SLOT(buttons_released, 24, uint16_t, (void))
ARCLET_ABI_SLOT(button_frames, 25, uint16_t, (uint32_t button))
ARCLET_ABI_SLOT(set_repeat, 26, void, (uint32_t delay_ms, uint32_t rate_ms))
ARCLET_ABI_SLOT(buttons_repeat, 27, uint16_t, (void))
ARCLET_ABI_SLOT(input_sources, 28, uint32_t, (void))
ARCLET_ABI_SLOT(stick, 29, int16_t, (uint32_t axis))
ARCLET_ABI_SLOT(gfx_begin, 30, int, (uint32_t mode))
ARCLET_ABI_SLOT(gfx_width, 31, int, (void))
ARCLET_ABI_SLOT(gfx_height, 32, int, (void))
ARCLET_ABI_SLOT(gfx_palette, 33, void, (uint32_t first, uint32_t count, const uint16_t *rgb565))
ARCLET_ABI_SLOT(gfx_mono_map, 34, void, (const uint8_t *levels))
ARCLET_ABI_SLOT(gfx_remap, 35, void, (uint32_t from, uint32_t to))
ARCLET_ABI_SLOT(gfx_camera, 36, void, (int x, int y))
ARCLET_ABI_SLOT(gfx_clip, 37, void, (int x, int y, int w, int h))
ARCLET_ABI_SLOT(gfx_clear, 38, void, (uint32_t color))
ARCLET_ABI_SLOT(gfx_pixel, 39, void, (int x, int y, uint32_t color))
ARCLET_ABI_SLOT(gfx_line, 40, void, (int x0, int y0, int x1, int y1, uint32_t color))
ARCLET_ABI_SLOT(gfx_rect, 41, void, (int x, int y, int w, int h, uint32_t color))
ARCLET_ABI_SLOT(gfx_fill_rect, 42, void, (int x, int y, int w, int h, uint32_t color))
ARCLET_ABI_SLOT(gfx_circle, 43, void, (int x, int y, int r, uint32_t color))
ARCLET_ABI_SLOT(gfx_fill_circle, 44, void, (int x, int y, int r, uint32_t color))
ARCLET_ABI_SLOT(gfx_image, 45, int32_t, (const ArcSprite *s))
ARCLET_ABI_SLOT(gfx_surface, 46, int32_t, (uint32_t w, uint32_t h, uint32_t format, uint32_t transparent, uint8_t **pixels))
ARCLET_ABI_SLOT(gfx_touch, 47, void, (int32_t image))
ARCLET_ABI_SLOT(gfx_release, 48, void, (int32_t image))
ARCLET_ABI_SLOT(gfx_draw, 49, void, (int32_t image, uint32_t frame, int x, int y, uint32_t flags))
ARCLET_ABI_SLOT(gfx_tilemap, 50, void, (int32_t tiles, const ArcTilemap *m, int x, int y))
ARCLET_ABI_SLOT(gfx_effect, 51, int32_t, (uint32_t effect, uint32_t strength))
ARCLET_ABI_SLOT(gfx_tag, 52, void, (uint32_t tag))
ARCLET_ABI_SLOT(gfx_pick, 53, uint32_t, (int x, int y))
ARCLET_ABI_SLOT(gfx_end_frame, 54, void, (void))
ARCLET_ABI_SLOT(r3d_texture, 55, int32_t, (const ArcTexture3 *t))
ARCLET_ABI_SLOT(r3d_mesh, 56, int32_t, (const ArcMesh3 *m))
ARCLET_ABI_SLOT(r3d_touch, 57, void, (int32_t handle))
ARCLET_ABI_SLOT(r3d_release, 58, void, (int32_t handle))
ARCLET_ABI_SLOT(r3d_begin, 59, int32_t, (const ArcView3 *view))
ARCLET_ABI_SLOT(r3d_draw, 60, int32_t, (int32_t mesh, const ArcDraw3 *d))
ARCLET_ABI_SLOT(r3d_face, 61, int32_t, (const ArcVertex3 *v, const ArcMaterial3 *m))
ARCLET_ABI_SLOT(r3d_shadow, 62, int32_t, (const ArcShadow3 *s))
ARCLET_ABI_SLOT(r3d_effect, 63, int32_t, (uint32_t effect, uint32_t strength))
ARCLET_ABI_SLOT(r3d_end, 64, int32_t, (int x, int y))
ARCLET_ABI_SLOT(r3d_pick, 65, uint32_t, (int x, int y))
ARCLET_ABI_SLOT(gfx_font, 66, int32_t, (const ArcFont *f))
ARCLET_ABI_SLOT(font_data, 67, const ArcFont *, (int32_t font))
ARCLET_ABI_SLOT(text_font, 68, void, (int32_t font))
ARCLET_ABI_SLOT(text_draw, 69, int, (const char *utf8, int x, int y, uint32_t color, uint32_t align))
ARCLET_ABI_SLOT(text_width, 70, int, (const char *utf8))
ARCLET_ABI_SLOT(text_box, 71, int, (const char *utf8, int x, int y, int w, uint32_t color, uint32_t align))
ARCLET_ABI_SLOT(tr, 72, const char *, (const ArcStrings *t, uint32_t id))
ARCLET_ABI_SLOT(snd_note, 73, void, (uint32_t ch, uint32_t wave, uint32_t hz, uint32_t volume, uint32_t ms))
ARCLET_ABI_SLOT(snd_sample, 74, void, (uint32_t ch, const ArcSample *s, uint32_t volume))
ARCLET_ABI_SLOT(snd_stop, 75, void, (uint32_t ch))
ARCLET_ABI_SLOT(music_play, 76, void, (const ArcSong *song))
ARCLET_ABI_SLOT(music_stop, 77, void, (void))
ARCLET_ABI_SLOT(music_playing, 78, int, (void))
ARCLET_ABI_SLOT(caps, 79, const ArcCaps *, (void))
ARCLET_ABI_SLOT(net_status, 80, int, (void))
ARCLET_ABI_SLOT(time_unix, 81, uint32_t, (void))
ARCLET_ABI_SLOT(http_get, 82, int32_t, (const char *url, void *buf, uint32_t size, int32_t *status))
ARCLET_ABI_SLOT(content_save, 83, int32_t, (const char *name, const void *data, uint32_t size))
ARCLET_ABI_SLOT(content_load, 84, int32_t, (const char *name, uint32_t offset, void *buf, uint32_t size))
ARCLET_ABI_SLOT(content_size, 85, int32_t, (const char *name))
ARCLET_ABI_SLOT(content_erase, 86, int32_t, (const char *name))
ARCLET_ABI_SLOT(system_app, 87, const void *, (void))
ARCLET_ABI_SLOT(achievement, 88, int32_t, (const char *code, const char *title, uint32_t goal, uint32_t progress))
ARCLET_ABI_SLOT(local, 89, int32_t, (int32_t operation, uint32_t argument, ArcLocal *info))
ARCLET_ABI_SLOT(memory_alloc, 90, void *, (size_t bytes, int prefer_external))
ARCLET_ABI_SLOT(memory_resize, 91, void *, (void *ptr, size_t bytes, int prefer_external))
ARCLET_ABI_SLOT(memory_free, 92, void, (void *ptr))
ARCLET_ABI_SLOT(memory_stats, 93, void, (ArcMemoryStats *stats))
ARCLET_ABI_SLOT(resource_size, 94, uint32_t, (void))
ARCLET_ABI_SLOT(resource_read, 95, int32_t, (uint32_t offset, void *buf, uint32_t size))
ARCLET_ABI_SLOT(resource_map, 96, const uint8_t *, (void))
ARCLET_ABI_SLOT(named_save_read, 97, int32_t, (const char *name, uint32_t offset, void *buf, uint32_t size))
ARCLET_ABI_SLOT(named_save_list, 98, int32_t, (uint32_t index, ArcSaveEntry *entry))
ARCLET_ABI_SLOT(named_save_delete, 99, int32_t, (const char *name))
ARCLET_ABI_SLOT(named_save_begin, 100, int32_t, (const char *name, uint32_t size))
ARCLET_ABI_SLOT(named_save_append, 101, int32_t, (const void *buf, uint32_t size))
ARCLET_ABI_SLOT(named_save_finish, 102, int32_t, (int commit))
#undef ARCLET_ABI_SLOT

// Caller-owned payloads: games allocate these exact sizes.
static_assert(sizeof(ArcLocal) == 256 && offsetof(ArcLocal, data) == 26);
static_assert(sizeof(ArcSaveEntry) == 40 && offsetof(ArcSaveEntry, size) == 36);
static_assert(sizeof(ArcMemoryPool) == 5 * kPtr);
static_assert(sizeof(ArcMemoryStats) == 12 * kPtr);
static_assert(offsetof(ArcMemoryStats, failed_size) == 10 * kPtr);
static_assert(sizeof(ArcSessionRequest) == 92 && sizeof(ArcSessionResult) == 184);
// Asset payloads are passed by pointer, and formats may contain nested pointers.
static_assert(sizeof(ArcSprite) == 8 + kPtr);
static_assert(sizeof(ArcTilemap) == 8 + kPtr && offsetof(ArcTilemap, map) == 8);
static_assert(sizeof(ArcFont) == (kPtr == 4 ? 20 : 32));
static_assert(sizeof(ArcStrings) == 2 * kPtr);
static_assert(sizeof(ArcSample) == kPtr + 8);
static_assert(sizeof(ArcSong) == 8 + 2 * kPtr);
static_assert(sizeof(ArcCaps) == 36 && offsetof(ArcCaps, flags) == 14);
static_assert(offsetof(ArcCaps, psram_free) == 20 && offsetof(ArcCaps, render) == 24);
static_assert(offsetof(ArcCaps, effects) == 26);
static_assert(offsetof(ArcCaps, render3d) == 28 && offsetof(ArcCaps, effects3d) == 30);
static_assert(offsetof(ArcCaps, hardware) == 32);
static_assert(sizeof(ArcDriverManifest) == 16 && offsetof(ArcDriverManifest, hardware) == 8 &&
              offsetof(ArcDriverManifest, priority) == 12);
// 3D payloads (render3d.h), and the driver interface of a render3d module.
static_assert(sizeof(ArcPoint3) == 6 && sizeof(ArcPose3) == 12 && sizeof(ArcVertex3) == 16);
static_assert(sizeof(ArcTexture3) == kPtr + 8 && offsetof(ArcTexture3, w) == kPtr);
static_assert(sizeof(ArcMaterial3) == 16 && offsetof(ArcMaterial3, depth_bias) == 10 &&
              offsetof(ArcMaterial3, texture) == 12);
static_assert(sizeof(ArcFace3) == 8 && sizeof(ArcMesh3) == 3 * kPtr + 8);
static_assert(sizeof(ArcLight3) == 8 && sizeof(ArcView3) == 28 && offsetof(ArcView3, flags) == 24);
static_assert(sizeof(ArcDraw3) == (kPtr == 4 ? 28 : 40) && offsetof(ArcDraw3, material) == (kPtr == 4 ? 12 : 16));
static_assert(sizeof(ArcShadow3) == 28 && offsetof(ArcShadow3, plane_y) == 16);
static_assert(sizeof(ArcDriverHost) == 2 * kPtr && offsetof(ArcDriverHost, sys) == kPtr);
static_assert(sizeof(ArcRender3d) == 8 + 12 * kPtr && offsetof(ArcRender3d, close) == 8);
static_assert(ARC_LANG_EN == 0 && ARC_LANG_UK == 1);
static_assert(ARC_LOCAL_MAX == 230 && ARC_LOCAL_PLAYERS == 4);
static_assert(ARC_CAP_NAMED_SAVES == (1 << 12));
}  // namespace arclet::engine::abi_layout
