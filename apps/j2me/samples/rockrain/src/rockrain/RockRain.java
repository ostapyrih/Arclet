package rockrain;

import javax.microedition.lcdui.Display;
import javax.microedition.midlet.MIDlet;

// A small MIDP game for testing Arclet's Java machine: dodge the falling rocks.
public class RockRain extends MIDlet {
  private Game game;

  protected void startApp() {
    if (game == null) {
      game = new Game(this);
      Display.getDisplay(this).setCurrent(game);
      new Thread(game).start();
    }
  }
  protected void pauseApp() {}
  protected void destroyApp(boolean unconditional) {
    if (game != null) game.stop();
  }
}
