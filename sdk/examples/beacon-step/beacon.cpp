// Beacon Step: small platforming example. The SDK supplies contact; the game
// owns gravity, jump velocity, controls, checkpoint and finishing rules.
#include <arclet/arclet_2d.h>

namespace {
using namespace arc::d2;
constexpr int tile_size = 8, cols = 34, rows = 15, goal = 246;
enum : uint8_t { Air, Stone };
#define ROW(n) uint8_t(0x##n##u >> 24), uint8_t(0x##n##u >> 16), uint8_t(0x##n##u >> 8), uint8_t(0x##n##u)
constexpr uint8_t tiles_data[] = {
  ROW(00000000), ROW(00000000), ROW(00000000), ROW(00000000),
  ROW(00000000), ROW(00000000), ROW(00000000), ROW(00000000),
  ROW(66666666), ROW(62622626), ROW(62211226), ROW(62122216),
  ROW(62222126), ROW(61222226), ROW(62221126), ROW(66666666),
};
constexpr uint8_t hero_data[] = {
  ROW(00177000), ROW(01777700), ROW(01765700), ROW(01777700),
  ROW(01888800), ROW(18888880), ROW(07888700), ROW(07707700),
  ROW(00177000), ROW(01777700), ROW(01765700), ROW(01777700),
  ROW(01888800), ROW(18888880), ROW(07888700), ROW(00777000),
};
constexpr uint8_t beacon_data[] = {
  ROW(00070000), ROW(00797000), ROW(07999700), ROW(79999970),
  ROW(00797000), ROW(00070000), ROW(00070000), ROW(00777000),
};
#undef ROW
constexpr ArcSprite tiles{8, 8, 4, ARC_NO_COLOR, 2, tiles_data};
constexpr ArcSprite hero{8, 8, 4, 0, 2, hero_data};
constexpr ArcSprite beacon{8, 8, 4, 0, 1, beacon_data};
constexpr uint16_t palette[16] = {
  0x0843, 0x1108, 0x226c, 0x3b0f, 0x61b1, 0x03a9, 0x8cf5, 0xffff,
  0xfcb0, 0xff81, 0xf9aa, 0x851e, 0x3569, 0x0533, 0x190b, 0,
};
constexpr uint8_t mono_levels[256] = {0, 0, 3, 0, 0, 0, 13, 16, 16, 16, 16, 8, 0, 0, 0, 0};
uint8_t cells[cols * rows];
const ArcTilemap world{&tiles, cols, rows, cells};
bool solid(uint8_t tile) { return tile == Stone; }

void makeMap() {
  for (int y = 0; y < rows; ++y) {
    for (int x = 0; x < cols; ++x) {
      const bool ceiling = y == 8 && (x == 2 || x == 3);
      const bool wall = x == 6 && y >= 10;
      const bool ledge = y >= 11 && x >= 9 && x <= 13;
      cells[y * cols + x] = y >= 12 || ceiling || wall || ledge ? Stone : Air;
    }
  }
}

struct Round {
  Rect player{16, 88, 6, 8};
  Motion motion;
  Animation walk{2, 95};
  int vy = 0, gravity_tail = 0;
  bool left = false, won = false;
  uint8_t last_hit = 0;
};
}  // namespace

extern "C" int game_main(const SystemApi *sys) {
  const bool mono = sys->display_class() == ARC_DISPLAY_MONO;
  const bool uk = sys->language() == ARC_LANG_UK;
  if (sys->gfx_begin(mono ? ARC_GFX_MONO : ARC_GFX_COLOR16)) return -1;
  sys->gfx_palette(0, 16, palette);
  if (mono) sys->gfx_mono_map(mono_levels);
  makeMap();
  arc::frameRate(30);
  const int width = arc::width(), height = arc::height();
  Round round;
  while (arc::running()) {
    const uint32_t elapsed = arc::nextFrame();
    const uint32_t dt = elapsed < 50 ? elapsed : 50;
    if (arc::pressed(ARC_BTN_B)) round = Round{};
    Rect &p = round.player;
    bool on_floor = grounded(world, p, solid);
    if (!round.won) {
      const int direction = int(arc::held(ARC_BTN_RIGHT)) - int(arc::held(ARC_BTN_LEFT));
      if (direction) round.left = direction < 0;
      const bool jumped = on_floor && arc::pressed(ARC_BTN_A);
      if (jumped) {
        round.vy = -215;
        round.gravity_tail = 0;
      }
      if (!on_floor || jumped) {
        round.gravity_tail += 750 * int(dt);
        round.vy += round.gravity_tail / 1000;
        round.gravity_tail %= 1000;
        if (round.vy > 270) round.vy = 270;
      }

      // hit describes the sweep; grounded() describes the actual resting pose.
      // No down input or positive Y step is needed to tell if we left a ledge.
      const MoveResult step = round.motion.stepContacts(world, p, direction * 108, round.vy, dt, solid);
      const uint8_t new_hits = step.hit & ~round.last_hit;
      if (new_hits & ContactCeiling) sys->log("Beacon Step: ceiling");
      if (new_hits & (ContactLeft | ContactRight)) sys->log("Beacon Step: wall");
      if (on_floor && !step.grounded() && !jumped) sys->log("Beacon Step: walked off ledge");
      if (!on_floor && step.grounded()) sys->log("Beacon Step: landed");
      round.last_hit = step.hit;
      if (step.hit & (ContactCeiling | ContactFloor)) round.vy = round.gravity_tail = 0;
      on_floor = step.grounded();

      if (on_floor && step.dx) round.walk.advance(dt);
      else if (on_floor) round.walk.reset();
      if (p.x >= goal && on_floor) {
        round.won = true;
        sys->log("Beacon Step: reached beacon");
      }
    }
    const Camera camera = follow(world, p, width, height);
    camera.apply();
    arc::clear(0);
    arc::tilemap(world, 0, 0);
    arc::sprite(beacon, 0, goal + 2, 88);
    arc::sprite(hero, on_floor ? round.walk.frame : 1, p.x - 1, p.y, round.left ? uint32_t(ARC_FLIP_X) : 0);
    arc::camera(0, 0);
    arc::font(ARC_FONT_SMALL);
    arc::text(uk ? "A: СТРИБОК  B: ЗНОВУ" : "A: JUMP  B: RESET", 3, 3, 7);
    if (round.won) {
      arc::fillRect(8, height / 2 - 9, width - 16, 17, 0);
      arc::rect(9, height / 2 - 8, width - 18, 15, 9);
      arc::text(uk ? "МАЯК ЗНАЙДЕНО!" : "BEACON REACHED!", width / 2, height / 2 - 3, 7, ARC_ALIGN_CENTER);
    }
    arc::endFrame();
  }
  return 0;
}
