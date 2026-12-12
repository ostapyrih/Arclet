package javax.microedition.lcdui;

import java.util.Vector;

public class Form extends Screen {
  private final Vector items = new Vector();
  private int scroll, maxScroll;

  public Form(String title) { setTitle(title); }
  public int append(String text) {
    if (text == null) throw new NullPointerException();
    int index = items.size();
    items.addElement(text);
    invalidate();
    return index;
  }
  public void key(int code, boolean down) {
    if (!down) return;
    int action = Canvas.actionOf(code);
    if (action == Canvas.FIRE) {
      Command primary = softCommand(true);
      if (primary != null) fire(primary);
      return;
    }
    if (action == Canvas.UP) scroll = Math.max(0, scroll - 1);
    if (action == Canvas.DOWN) scroll = Math.min(maxScroll, scroll + 1);
    invalidate();
  }
  void paintContent(Graphics graphics, int top) {
    Font font = graphics.getFont();
    int height = font.getHeight() + 1;
    Command primary = softCommand(true), secondary = softCommand(false);
    int bottom = getHeight();
    if (primary != null || secondary != null) {
      bottom -= height + 1;
      graphics.drawLine(0, bottom, getWidth() - 1, bottom);
      int split = primary != null && secondary != null ? getWidth() / 2 : getWidth();
      if (primary != null) {
        graphics.setClip(0, bottom + 1, split, height);
        graphics.drawString(primary.getLabel(), 2, bottom + 1, Graphics.TOP | Graphics.LEFT);
      }
      if (secondary != null) {
        int left = primary == null ? 0 : split;
        graphics.setClip(left, bottom + 1, getWidth() - left, height);
        graphics.drawString(secondary.getLabel(), getWidth() - 2, bottom + 1, Graphics.TOP | Graphics.RIGHT);
      }
      graphics.setClip(0, top, getWidth(), Math.max(0, bottom - top));
    }
    int rows = Math.max(1, (bottom - top) / height);
    int line = 0, width = getWidth() - 4;
    for (int i = 0; i < items.size(); i++) {
      String text = (String) items.elementAt(i);
      int start = 0;
      do {
        int end = start, space = -1, used = 0;
        while (end < text.length() && text.charAt(end) != '\n') {
          char c = text.charAt(end);
          used += font.charWidth(c);
          if (used > width && end > start) break;
          if (c == ' ') space = end;
          end++;
        }
        int next = end;
        if (end < text.length()) {
          if (text.charAt(end) == '\n') next++;
          else if (space > start) {
            end = space;
            next = space + 1;
          }
        }
        if (line >= scroll && line - scroll < rows)
          graphics.drawSubstring(text, start, end - start, 2, top + (line - scroll) * height,
                                 Graphics.TOP | Graphics.LEFT);
        line++;
        start = next;
      } while (start < text.length());
    }
    maxScroll = Math.max(0, line - rows);
  }
}
