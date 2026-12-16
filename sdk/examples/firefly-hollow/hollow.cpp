// Firefly Hollow: one tilemap for both drawing and collision.
#include <arclet/arclet_2d.h>

namespace {
using arc::d2::Rect;

// Night, moss, pine, mint, river, gold and fox-red. The separate mono ramp
// keeps the fox, lights and bridges readable without changing game logic.
constexpr uint16_t palette[] = {
  0x0843, 0x1168, 0x126b, 0x1b70, 0x2d56, 0x8617, 0xffff, 0xffae,
  0xfd48, 0xdb04, 0x0a36, 0x341e, 0x7230, 0xc453, 0x590c, 0x0000
};
constexpr uint8_t levels[256] = {0, 0, 0, 4, 10, 16, 16, 16, 16, 8, 3, 12, 0, 16, 0, 0};

enum Tile : uint8_t { Grass, Sprout, Tree, Water, Bridge };
// Eight hex digits per row, packed high nibble first like ArcSprite.
#define ROW(n) uint8_t(0x##n##u >> 24), uint8_t(0x##n##u >> 16), uint8_t(0x##n##u >> 8), uint8_t(0x##n##u)
constexpr uint8_t scenery[] = {
  ROW(11111111), ROW(11111111), ROW(11111111), ROW(11111111),
  ROW(11111111), ROW(11111111), ROW(11111111), ROW(11111111),
  ROW(11111111), ROW(11111111), ROW(11114111), ROW(11313111),
  ROW(11133111), ROW(11111111), ROW(11111111), ROW(11111111),
  ROW(11054011), ROW(10554401), ROW(04544330), ROW(04443330),
  ROW(03433220), ROW(10332201), ROW(110dc011), ROW(11000011),
  ROW(aaaaaaaa), ROW(aaabbaaa), ROW(abbaabba), ROW(aaaaaaaa),
  ROW(aaaaaaaa), ROW(baaaaaab), ROW(abbaabba), ROW(aaaaaaaa),
  ROW(00000000), ROW(d88cd88c), ROW(dddcdddc), ROW(dcdcdddc),
  ROW(dddcdddc), ROW(dddcdcdc), ROW(d88cd88c), ROW(00000000),
};
constexpr uint8_t fox[] = {
  ROW(0f0000f0), ROW(0f8ff8f0), ROW(0f8888f0), ROW(0f8f8ff0),
  ROW(0f666ff0), ROW(699966f0), ROW(099888f0), ROW(006ff600),
  ROW(0f0000f0), ROW(0f8ff8f0), ROW(0f8888f0), ROW(0f8f8ff0),
  ROW(6f666ff0), ROW(999966f0), ROW(099888f0), ROW(06f00f60),
};
constexpr uint8_t light[] = {
  ROW(00000000), ROW(00070000), ROW(00070000), ROW(00767000),
  ROW(07666700), ROW(00767000), ROW(00070000), ROW(00070000),
};
#undef ROW
constexpr ArcSprite tiles{8, 8, 4, ARC_NO_COLOR, 5, scenery};
constexpr ArcSprite hero{8, 8, 4, 0, 2, fox};
constexpr ArcSprite star{8, 8, 4, 0, 1, light};
constexpr int cols = 32, rows = 20;
uint8_t cells[cols * rows];
const ArcTilemap world{&tiles, cols, rows, cells};

void makeMap() {
  for (int y = 0; y < rows; ++y) {
    for (int x = 0; x < cols; ++x) {
      Tile tile = (x * 7 + y * 13 + x * y) % 11 == 3 ? Sprout : Grass;
      if (x == 15 || x == 16) tile = (y == 5 || y == 6 || y == 13 || y == 14) ? Bridge : Water;
      if (!x || !y || x == cols - 1 || y == rows - 1 ||
          (x == 8 && y < 9) || (x == 23 && y > 10) ||
          (y == 12 && x > 2 && x < 11) || (y == 8 && x > 20 && x < 29))
        tile = Tree;
      cells[y * cols + x] = tile;
    }
  }
}

bool solid(uint8_t tile) { return tile == Tree || tile == Water; }

bool overlaps(Rect a, Rect b) {
  return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

bool collectsAlongPath(Rect from, Rect to, Rect item) {
  // Actual movement is X then Y. Sweeping the bounding box of both legs
  // together would also collect things in the corner we never crossed.
  const int left = from.x < to.x ? from.x : to.x;
  const int top = from.y < to.y ? from.y : to.y;
  return overlaps({left, from.y, from.w + (from.x > to.x ? from.x - to.x : to.x - from.x), from.h}, item) ||
         overlaps({to.x, top, from.w, from.h + (from.y > to.y ? from.y - to.y : to.y - from.y)}, item);
}

struct Round {
  Rect player{4 * 8, 5 * 8, 8, 8};
  arc::d2::Animation walk{hero.frames, 110};
  arc::d2::Motion motion;
  bool left = false;
  bool found[3] = {};
  int score = 0;
};
}  // namespace

extern "C" int game_main(const SystemApi *sys) {
  const bool mono = sys->display_class() == ARC_DISPLAY_MONO;
  if (sys->gfx_begin(mono ? ARC_GFX_MONO : ARC_GFX_COLOR16)) return -1;
  sys->gfx_palette(0, 16, palette);
  if (mono) sys->gfx_mono_map(levels);
  makeMap();
  arc::frameRate(30);
  Round round;
  const int w = arc::width(), h = arc::height();
  constexpr int lights[3][2] = {{5, 8}, {13, 14}, {27, 4}};
  while (arc::running()) {
    const uint32_t elapsed = arc::nextFrame();
    const uint32_t dt = elapsed < 70 ? elapsed : 70;  // no lurch after a long stall
    if (arc::pressed(ARC_BTN_A)) round = Round{};
    Rect &p = round.player;
    const Rect previous = p;
    if (round.score < 3) {
      const int dx = arc::held(ARC_BTN_RIGHT) - arc::held(ARC_BTN_LEFT);
      const int dy = arc::held(ARC_BTN_DOWN) - arc::held(ARC_BTN_UP);
      if (dx) round.left = dx < 0;
      const int speed = arc::held(ARC_BTN_B) ? 330 : 60;
      const int axis_speed = dx && dy ? speed * 7 / 10 : speed;
      round.motion.step(world, p, dx * axis_speed, dy * axis_speed, dt, solid);
      if (round.motion.active()) round.walk.advance(dt);
      else round.walk.reset();
    }
    arc::d2::follow(world, p, w, h).apply();
    arc::tilemap(world, 0, 0);
    // Actors and two taller tree crowns go into the same depth-sorted list.
    // A crown overhangs its solid base, but its foot stays at that base.
    arc::d2::ActorSprite actors[6] = {
        {&tiles, Tree, 8 * 8, 8 * 8 - 3, 9 * 8},
        {&tiles, Tree, 23 * 8, 11 * 8 - 3, 12 * 8},
    };
    size_t actor_count = 2;
    for (int i = 0; i < 3; ++i) {
      if (round.found[i]) continue;
      const int x = lights[i][0] * 8, y = lights[i][1] * 8;
      if (collectsAlongPath(previous, p, {x, y, 8, 8})) {
        round.found[i] = true;
        if (++round.score == 3) sys->log("Firefly Hollow: all lights collected");
      } else {
        actors[actor_count++] = {&star, 0, x, y - int((sys->frame_count() / 12) & 1), y + 8};
      }
    }
    actors[actor_count++] = {&hero, round.walk.frame, p.x, p.y, p.y + p.h, round.left ? uint32_t(ARC_FLIP_X) : 0};
    arc::d2::drawActors(actors, actor_count);
    arc::camera(0, 0);
    arc::fillRect(0, 0, 27, 10, 0);
    arc::sprite(star, 0, 1, 0);
    const char count[] = {char('0' + round.score), '/', '3', 0};
    arc::text(count, 9, 1, 6);
    if (round.score == 3) {
      arc::fillRect(8, h / 2 - 9, w - 16, 18, 0);
      arc::rect(9, h / 2 - 8, w - 18, 16, 7);
      arc::text(sys->language() == ARC_LANG_UK ? "Готово! A: ще" : "Lit! A: replay",
                w / 2, h / 2 - 4, 6, ARC_ALIGN_CENTER);
    }
    arc::endFrame();
  }
  return 0;
}
