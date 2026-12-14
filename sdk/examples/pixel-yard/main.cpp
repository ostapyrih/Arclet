#include <arclet/rooms.h>
#include <arclet/world.h>
#include "shared.h"

extern "C" int game_main(const SystemApi *sys) {
  bool mono = sys->display_class()==ARC_DISPLAY_MONO;
  if (sys->gfx_begin(mono ? ARC_GFX_MONO : ARC_GFX_COLOR16)) return -1;
  arc::frameRate(30);
  arc::font(ARC_FONT_SMALL);
  arc::World<Scene, Move> yard;
  ArcLocal connection{};
  if(arc::match(connection)<0 && !arc::rooms::yard())return 0;
  Tile cursor{};
  int cell = arc::height()/8;
  if (cell>arc::width()/16) cell=arc::width()/16;
  int x=(arc::width()-cell*16)/2, y=(arc::height()-cell*8)/2;
  while (arc::running()) {
    arc::nextFrame();
    arc::clear(0);
    yard.poll(sys->millis());
    if (!yard.ready()) {
      arc::text(yard.lost() ? "Disconnected" : "Join a server",arc::width()/2,arc::height()/2-4,7,ARC_ALIGN_CENTER);
    } else {
      if (!yard.busy()) {
        int dx=int(arc::held(ARC_BTN_RIGHT))-int(arc::held(ARC_BTN_LEFT));
        int dy=int(arc::held(ARC_BTN_DOWN))-int(arc::held(ARC_BTN_UP));
        cursor.x=(cursor.x+dx+16)%16;
        cursor.y=(cursor.y+dy+8)%8;
        bool paint=arc::pressed(ARC_BTN_A);
        if (dx || dy || paint) yard.send({cursor,(unsigned char)paint});
      }
      for (int j=0;j<8;++j) for (int i=0;i<16;++i) {
        bool on = yard.state.board.row[j] & (1u<<i);
        arc::fillRect(x+i*cell+2,y+j*cell+2,on?cell-4:1,on?cell-4:1,on && !mono ? 11 : 7);
      }
      for (int i=0;i<32;++i) if ((yard.players & (1u<<i)) && i!=yard.seat()) {
        Tile p=yard.state.cursor[i];
        arc::rect(x+p.x*cell+1,y+p.y*cell+1,cell-2,cell-2,mono?7:9);
      }
      arc::rect(x+cursor.x*cell,y+cursor.y*cell,cell,cell,7);
    }
    arc::endFrame();
    if (arc::pressed(ARC_BTN_B)) break;
  }
  return 0;
}
