#include <arclet/rooms.h>
#include <arclet/arclet.h>
#include <stdio.h>

extern "C" int game_main(const SystemApi *sys) {
  bool mono = sys->display_class() == ARC_DISPLAY_MONO;
  if (sys->gfx_begin(mono ? ARC_GFX_MONO : ARC_GFX_COLOR16)) return -1;
  arc::frameRate(30);
  arc::font(ARC_FONT_SMALL);
  const int w = arc::width(), ink = 7, accent = mono ? 7 : 11;
  const int top = (arc::height() - 64) / 2;
  ArcLocal room{};
  bool online = arc::match(room) == 0;
  uint8_t score[4]{}, winner = 0;
  bool failed = false;
  int pick = 0, tick = 0;
  while (arc::running()) {
    arc::nextFrame();
    arc::clear(0);
    const bool a = arc::pressed(ARC_BTN_A), b = arc::pressed(ARC_BTN_B);
    auto label = [&](const char *text, int y) { arc::text(text, w/2, top + y, ink, ARC_ALIGN_CENTER); };
    char line[36];
    if (room.state == ARC_LOCAL_IDLE) {
      label("TAP RACE", 5);
      label("A   Create race", 22);
      label("B   Find race", 34);
      label(failed ? "Radio unavailable" : "Up   Online", 52);
      if (!online && arc::pressed(ARC_BTN_UP)) {
        online=arc::rooms::race();
        if (online) arc::match(room);
      }
      if (a || b) {
        failed = arc::local(room, a ? ARC_LOCAL_HOST : ARC_LOCAL_SCAN, 1) < 0;
        winner = pick = tick = 0;
        for (auto &s : score) s = 0;
      }
    } else if (b) {
      if (online) break;
      arc::local(room, ARC_LOCAL_LEAVE);
    } else {
      if (online) arc::match(room); else arc::local(room);
      if (room.state == ARC_LOCAL_SEARCH) {
        label("Choose room   B Back", 2);
        if (arc::pressed(ARC_BTN_DOWN)) pick = (pick + 1) % 4;
        if (arc::pressed(ARC_BTN_UP)) pick = (pick + 3) % 4;
        for (int i = 0; i < 4; ++i) {
          if (room.rooms[i]) snprintf(line, sizeof line, "%c %08X", i == pick ? '>' : ' ', unsigned(room.rooms[i]));
          else snprintf(line, sizeof line, "%c --------", i == pick ? '>' : ' ');
          label(line, 16 + 11*i);
        }
        if (a && room.rooms[pick]) arc::local(room, ARC_LOCAL_JOIN, room.rooms[pick]);
      } else if (room.state == ARC_LOCAL_JOINING) label("Joining...", 22);
      else if (room.state == ARC_LOCAL_LOST) label("Room lost   B Back", 22);
      else if (room.state == ARC_LOCAL_LOBBY) {
        snprintf(line, sizeof line, "Room %08X", unsigned(room.room));
        label(line, 2);
        for (int i = 0; i < 4; ++i) if (room.players & (1 << i)) {
          snprintf(line, sizeof line, "%c P%d  %s", room.slot == i ? '>' : ' ', i+1,
                   (room.ready & (1 << i)) ? "Ready" : "Waiting");
          label(line, 13 + 9*i);
        }
        label(room.slot ? "A Ready   B Leave" : "A Start   B Leave", 54);
        if (a) arc::local(room, room.slot ? ARC_LOCAL_READY : ARC_LOCAL_START, 1);
      } else if (room.state == ARC_LOCAL_PLAYING) {
        // Repeat absolute values. Only the host declares a winner.
        if (room.sender < 4 && room.size == 2 && room.data[0] <= 20) {
          score[room.sender] = room.data[0];
          if (!room.sender && room.data[1] <= 4) winner = room.data[1];
        }
        if (a && !winner && score[room.slot] < 20) ++score[room.slot];
        if (!room.slot && !winner)
          for (int i = 0; i < 4; ++i) if (score[i] == 20) { winner = i+1; break; }
        if (++tick == 4) {
          tick = 0;
          room.size = 2;
          room.data[0] = score[room.slot];
          room.data[1] = winner;
          if (online) arc::match(room, ARC_MATCH_SEND); else arc::local(room, ARC_LOCAL_SEND);
        }
        if (winner) snprintf(line, sizeof line, "P%d wins!", int(winner));
        label(winner ? line : "Tap A to reach 20", 2);
        for (int i = 0; i < 4; ++i) if (room.players & (1 << i)) {
          snprintf(line, sizeof line, "%c%d", room.slot == i ? '>' : ' ', i+1);
          arc::text(line, 2, top + 14 + i*10, ink);
          arc::rect(18, top+14+i*10, w-22, 7, ink);
          if (score[i]) arc::fillRect(20, top+16+i*10, (w-26)*score[i]/20, 3, accent);
        }
        label("B Leave", 55);
      }
    }
    arc::endFrame();
  }
  if (!online) arc::local(room, ARC_LOCAL_LEAVE);
  return 0;
}
