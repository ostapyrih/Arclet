/* Arclet SDK: the header a native game includes.
 *
 *   #include <arclet/arclet.h>
 *   extern "C" int game_main(const SystemApi *sys) { ... }
 *
 * `arc_sys` is the same SystemApi pointer, set before game_main runs (sdk/runtime/crt.cpp),
 * so helper functions do not need it passed around. The C++ namespace `arc` below
 * only shortens the calls; it adds no code of its own.
 */
#ifndef ARCLET_ARCLET_H
#define ARCLET_ARCLET_H
#include <arclet/system_api.h>

#ifdef __cplusplus
extern "C" {
#endif
extern const SystemApi *arc_sys;
#ifdef __cplusplus
}

namespace arc {
inline const SystemApi &sys() { return *arc_sys; }
inline int networkStatus() { return arc_network_status(arc_sys); }
struct Achievement {
  const char *code, *title;
  uint32_t goal;
  int32_t progress(uint32_t value) const {
    if (!(sys().caps()->flags & ARC_CAP_ACHIEVEMENTS)) return -1;
    return sys().achievement(code, title, goal, value > goal ? goal : value);
  }
  int32_t unlock() const { return progress(goal); }
};
inline int32_t local(ArcLocal &info, int32_t op = ARC_LOCAL_POLL, uint32_t arg = 0) {
  if (!(sys().caps()->flags & ARC_CAP_LOCAL)) return -1;
  return sys().local(op, arg, &info);
}
inline int32_t match(ArcLocal &state, int32_t op = ARC_MATCH_POLL) {
  if (!(sys().caps()->flags & ARC_CAP_MATCH)) return -1;
  return sys().local(op, 0, &state);
}
// frame loop
inline void frameRate(uint32_t fps) { arc_sys->set_frame_rate(fps); }
inline uint32_t nextFrame() { return arc_sys->next_frame(); }
inline bool running() { return !arc_sys->should_exit(); }
// input
inline bool held(uint16_t b) { return arc_sys->buttons_held() & b; }
inline bool pressed(uint16_t b) { return arc_sys->buttons_pressed() & b; }
inline bool released(uint16_t b) { return arc_sys->buttons_released() & b; }
inline bool repeat(uint16_t b) { return arc_sys->buttons_repeat() & b; }
// graphics
inline int width() { return arc_sys->gfx_width(); }
inline int height() { return arc_sys->gfx_height(); }
inline void clear(uint32_t c) { arc_sys->gfx_clear(c); }
inline void pixel(int x, int y, uint32_t c) { arc_sys->gfx_pixel(x, y, c); }
inline void line(int x0, int y0, int x1, int y1, uint32_t c) { arc_sys->gfx_line(x0, y0, x1, y1, c); }
inline void rect(int x, int y, int w, int h, uint32_t c) { arc_sys->gfx_rect(x, y, w, h, c); }
inline void fillRect(int x, int y, int w, int h, uint32_t c) { arc_sys->gfx_fill_rect(x, y, w, h, c); }
inline void circle(int x, int y, int r, uint32_t c) { arc_sys->gfx_circle(x, y, r, c); }
inline void fillCircle(int x, int y, int r, uint32_t c) { arc_sys->gfx_fill_circle(x, y, r, c); }
inline void sprite(const ArcSprite &s, uint32_t frame, int x, int y, uint32_t flags = 0) { arc_sys->gfx_sprite(&s, frame, x, y, flags); }
inline void tilemap(const ArcTilemap &m, int x, int y) { arc_sys->gfx_tilemap(&m, x, y); }
inline void camera(int x, int y) { arc_sys->gfx_camera(x, y); }
inline void endFrame() { arc_sys->gfx_end_frame(); }
// text
inline void font(uint32_t id) { arc_sys->text_font(arc_sys->font_builtin(id)); }
inline void font(const ArcFont &f) { arc_sys->text_font(&f); }
inline int text(const char *s, int x, int y, uint32_t c, uint32_t align = ARC_ALIGN_LEFT) { return arc_sys->text_draw(s, x, y, c, align); }
inline const char *tr(const ArcStrings &t, uint32_t id) { return arc_sys->tr(&t, id); }
// sound
inline void note(uint32_t ch, uint32_t wave, uint32_t hz, uint32_t vol, uint32_t ms) { arc_sys->snd_note(ch, wave, hz, vol, ms); }
inline void music(const ArcSong &s) { arc_sys->music_play(&s); }
// saves
template <class T> bool load(uint32_t slot, T &v) { return arc_sys->save_load(slot, &v, sizeof v) == int32_t(sizeof v); }
template <class T> bool store(uint32_t slot, const T &v) { return arc_sys->save_store(slot, &v, sizeof v) == int32_t(sizeof v); }
template <class T> bool kvGet(const char *k, T &v) { return arc_sys->kv_get(k, &v, sizeof v) == int32_t(sizeof v); }
template <class T> bool kvSet(const char *k, const T &v) { return arc_sys->kv_set(k, &v, sizeof v) == int32_t(sizeof v); }
}  // namespace arc
#endif
#endif /* ARCLET_ARCLET_H */
