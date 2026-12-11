package javax.microedition.lcdui.game;

import com.arclet.midp.Host;
import com.arclet.midp.Main;
import javax.microedition.lcdui.Canvas;
import javax.microedition.lcdui.Graphics;
import javax.microedition.lcdui.Image;

public abstract class GameCanvas extends Canvas {
  public static final int UP_PRESSED = 1 << UP, DOWN_PRESSED = 1 << DOWN, LEFT_PRESSED = 1 << LEFT,
                          RIGHT_PRESSED = 1 << RIGHT, FIRE_PRESSED = 1 << FIRE, GAME_A_PRESSED = 1 << GAME_A,
                          GAME_B_PRESSED = 1 << GAME_B, GAME_C_PRESSED = 1 << GAME_C, GAME_D_PRESSED = 1 << GAME_D;
  private final Image buffer;
  private final boolean suppress;

  protected GameCanvas(boolean suppressKeyEvents) {
    suppress = suppressKeyEvents;
    buffer = Image.createImage(Host.width(), Host.height());
  }
  protected Graphics getGraphics() { return buffer.getGraphics(); }
  public int getKeyStates() { return Main.keyStates(); }
  public void paint(Graphics g) { g.drawImage(buffer, 0, 0, Graphics.TOP | Graphics.LEFT); }
  public void flushGraphics() {
    synchronized (Main.lock) {
      Host.present(buffer.pixelsForHost(), buffer.getWidth(), buffer.getHeight());
    }
  }
  public void flushGraphics(int x, int y, int w, int h) { flushGraphics(); }
  public void key(int code, boolean down) {
    if (!suppress || code == -6 || code == -7 || actionOf(code) == 0) super.key(code, down);
  }
}
