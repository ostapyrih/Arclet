package javax.microedition.lcdui;

import com.arclet.midp.Host;
import com.arclet.midp.Main;

public abstract class Canvas extends Displayable {
  public static final int UP = 1, DOWN = 6, LEFT = 2, RIGHT = 5, FIRE = 8, GAME_A = 9, GAME_B = 10, GAME_C = 11,
                          GAME_D = 12;
  public static final int KEY_NUM0 = 48, KEY_NUM1 = 49, KEY_NUM2 = 50, KEY_NUM3 = 51, KEY_NUM4 = 52, KEY_NUM5 = 53,
                          KEY_NUM6 = 54, KEY_NUM7 = 55, KEY_NUM8 = 56, KEY_NUM9 = 57, KEY_STAR = 42, KEY_POUND = 35;
  private boolean dirty = true;

  protected Canvas() {}
  protected abstract void paint(Graphics g);
  protected void keyPressed(int code) {}
  protected void keyReleased(int code) {}
  protected void keyRepeated(int code) {}
  protected void pointerPressed(int x, int y) {}
  protected void pointerReleased(int x, int y) {}
  protected void pointerDragged(int x, int y) {}
  protected void showNotify() {}
  protected void hideNotify() {}
  public boolean hasPointerEvents() { return false; }
  public boolean hasPointerMotionEvents() { return false; }
  public boolean hasRepeatEvents() { return false; }
  public boolean isDoubleBuffered() { return true; }
  public void setFullScreenMode(boolean on) {}

  public static int actionOf(int code) {
    switch (code) {
      case -1: case KEY_NUM2: return UP;
      case -2: case KEY_NUM8: return DOWN;
      case -3: case KEY_NUM4: return LEFT;
      case -4: case KEY_NUM6: return RIGHT;
      case -5: case KEY_NUM5: return FIRE;
      case KEY_NUM7: return GAME_A;
      case KEY_NUM9: return GAME_B;
      case KEY_STAR: return GAME_C;
      case KEY_POUND: return GAME_D;
      default: return 0;
    }
  }
  public int getGameAction(int code) { return actionOf(code); }
  public int getKeyCode(int action) {
    switch (action) {
      case UP: return -1;
      case DOWN: return -2;
      case LEFT: return -3;
      case RIGHT: return -4;
      case FIRE: return -5;
      case GAME_A: return KEY_NUM7;
      case GAME_B: return KEY_NUM9;
      case GAME_C: return KEY_STAR;
      case GAME_D: return KEY_POUND;
      default: throw new IllegalArgumentException();
    }
  }
  public String getKeyName(int code) {
    switch (code) {
      case -1: return "Up";
      case -2: return "Down";
      case -3: return "Left";
      case -4: return "Right";
      case -5: return "Fire";
      case -6: return "Soft1";
      case -7: return "Soft2";
      default:
        if (code > 0) return String.valueOf((char) code);
        throw new IllegalArgumentException();
    }
  }

  public final void repaint() { dirty = true; }
  public final void repaint(int x, int y, int w, int h) { dirty = true; }
  public final void serviceRepaints() {
    if (isShown()) servicePending();
  }
  void servicePending() {
    synchronized (Main.lock) {
      if (!dirty) return;
      dirty = false;
      paintNow();
    }
  }
  void paintNow() {
    if (this instanceof javax.microedition.lcdui.game.GameCanvas) {  // it has its own buffer
      ((javax.microedition.lcdui.game.GameCanvas) this).flushGraphics();
      return;
    }
    Image s = Display.screen();
    Graphics g = s.getGraphics();
    paint(g);
    Host.present(s.pixels, s.width, s.height);
  }
  public void key(int code, boolean down) {
    if (down) keyPressed(code);
    else keyReleased(code);
  }
  void shown() {
    dirty = true;
    showNotify();
  }
  void hidden() { hideNotify(); }
}
