#include <arclet/rooms.h>
#include <arclet/arclet.h>
#include <stdio.h>

extern "C" int game_main(const SystemApi *sys) {
  const bool mono = sys->display_class() == ARC_DISPLAY_MONO;
  if (sys->gfx_begin(mono ? ARC_GFX_MONO : ARC_GFX_COLOR16)) return -1;
  arc::frameRate(30);
  arc::font(ARC_FONT_SMALL);
  ArcLocal room{};
  if(arc::match(room)<0 && !arc::rooms::race()) return 0;
  int winner = 0, taps = 0, frame = 0;
  unsigned char scores[4]{};
  const int w = arc::width(), top = (arc::height()-64)/2;
  while (arc::running()) {
    arc::nextFrame();
    arc::clear(0);
    int status = arc::match(room);
    if (room.size == 5 && room.sender == 255) {
      for (int i=0;i<4;i++) scores[i]=room.data[i];
      winner=room.data[4];
    }
    if (status<0 || room.state!=ARC_LOCAL_PLAYING) {
      arc::text(status<0 ? "Match unavailable" : room.state==ARC_LOCAL_LOST ? "Match ended" : "Waiting for players",
                w/2,top+24,7,ARC_ALIGN_CENTER);
    } else {
      if (taps<scores[room.slot]) taps=scores[room.slot];
      if (!winner && arc::pressed(ARC_BTN_A) && taps<20) ++taps;
      if (taps>scores[room.slot] && ++frame%3==0) {
        room.data[0]=scores[room.slot]+1;
        room.size=1;
        arc::match(room,ARC_MATCH_SEND);
      }
      char text[24];
      if (winner) snprintf(text,sizeof text,"P%d wins!",winner);
      arc::text(winner ? text : "Tap A to reach 20",w/2,top+3,7,ARC_ALIGN_CENTER);
      for (int i=0;i<4;++i) if (room.players & (1<<i)) {
        snprintf(text,sizeof text,"%c%d",room.slot==i?'>':' ',i+1);
        arc::text(text,2,top+15+i*11,7);
        arc::rect(18,top+15+i*11,w-22,7,7);
        if (scores[i]) arc::fillRect(20,top+17+i*11,(w-26)*scores[i]/20,3,mono?7:11);
      }
    }
    arc::endFrame();
    if (arc::pressed(ARC_BTN_B)) break;
  }
  return 0;
}
