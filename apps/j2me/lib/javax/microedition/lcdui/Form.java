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
    if (action == Canvas.UP) scroll = Math.max(0, scroll - 1);
    if (action == Canvas.DOWN) scroll = Math.min(maxScroll, scroll + 1);
    invalidate();
  }
  void paintContent(Graphics graphics, int top) {
    Font font = graphics.getFont();
    int height = font.getHeight() + 1;
    int rows = Math.max(1, (getHeight() - top) / height);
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
