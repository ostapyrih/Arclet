package javax.microedition.lcdui;

import com.arclet.midp.Host;
import com.arclet.midp.Main;
import javax.microedition.midlet.MIDlet;

public class Display {
  public static final int LIST_ELEMENT = 1, CHOICE_GROUP_ELEMENT = 2, ALERT = 3;
  public static final int COLOR_BACKGROUND = 0, COLOR_FOREGROUND = 1, COLOR_HIGHLIGHTED_BACKGROUND = 2,
                          COLOR_HIGHLIGHTED_FOREGROUND = 3, COLOR_BORDER = 4, COLOR_HIGHLIGHTED_BORDER = 5;
  private static Display display;
  private static Displayable current;
  static Image screen;  // what Canvas.paint() draws into

  private Display() {}
  public static Display getDisplay(MIDlet m) {
    if (display == null) display = new Display();
    return display;
  }
  public static Displayable current() { return current; }
  public Displayable getCurrent() { return current; }
  public void setCurrent(Displayable d) {
    if (d == null || d == current) return;
    synchronized (Main.lock) {
      if (current != null) current.hidden();
      current = d;
      d.shown();
    }
  }
  public void setCurrent(Alert a, Displayable next) { setCurrent(next); }
  public boolean isColor() { return Host.isColor(); }
  public int numColors() { return Host.isColor() ? 256 : 16; }
  public int numAlphaLevels() { return 2; }
  public boolean vibrate(int ms) {
    Host.vibrate(ms);
    return true;
  }
  public boolean flashBacklight(int ms) { return false; }
  public void callSerially(Runnable r) { Main.callSerially(r); }
  public int getColor(int which) {
    return which == COLOR_BACKGROUND || which == COLOR_HIGHLIGHTED_FOREGROUND ? 0xFFFFFF : 0;
  }
  public int getBorderStyle(boolean highlighted) { return 0; }
  public int getBestImageWidth(int kind) { return 16; }
  public int getBestImageHeight(int kind) { return 16; }

  static Image screen() {
    if (screen == null) screen = Image.createImage(Host.width(), Host.height());
    return screen;
  }
  // Called by the event thread: paints a canvas that asked for it.
  public static void servicePending() {
    Displayable d = current;
    if (d instanceof Canvas) ((Canvas) d).servicePending();
  }
}
