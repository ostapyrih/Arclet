package javax.microedition.lcdui;

import java.util.Vector;

public abstract class Displayable {
  private String title;
  private final Vector commands = new Vector();
  private CommandListener listener;
  Displayable() {}
  public String getTitle() { return title; }
  public void setTitle(String s) { title = s; }
  public Ticker getTicker() { return null; }
  public void setTicker(Ticker t) {}
  public boolean isShown() { return Display.current() == this; }
  public void addCommand(Command c) {
    if (c == null) throw new NullPointerException();
    if (!commands.contains(c)) commands.addElement(c);
  }
  public void removeCommand(Command c) { commands.removeElement(c); }
  public void setCommandListener(CommandListener l) { listener = l; }
  public int getWidth() { return com.arclet.midp.Host.width(); }
  public int getHeight() { return com.arclet.midp.Host.height(); }
  protected void sizeChanged(int w, int h) {}

  // Soft keys: the right one takes Back / Exit / Cancel / Stop, the left one the rest
  // (if there is no "back" kind, the right one takes the second command).
  public Command softCommand(boolean left) {
    Command first = null, back = null, second = null;
    for (int i = 0; i < commands.size(); i++) {
      Command c = (Command) commands.elementAt(i);
      int t = c.getCommandType();
      boolean isBack = t == Command.BACK || t == Command.EXIT || t == Command.CANCEL || t == Command.STOP;
      if (isBack) {
        if (back == null || c.getPriority() < back.getPriority()) back = c;
      } else if (first == null || c.getPriority() < first.getPriority()) {
        if (first != null) second = first;
        first = c;
      } else if (second == null) {
        second = c;
      }
    }
    if (left) return first != null ? first : back;
    return first != null && back != null ? back : back == null ? second : null;
  }
  public void fire(Command c) {
    if (listener != null) listener.commandAction(c, this);
  }
  void shown() {}
  void hidden() {}
  void paintNow() {}
  void servicePending() {}
  public void key(int code, boolean down) {}
}
