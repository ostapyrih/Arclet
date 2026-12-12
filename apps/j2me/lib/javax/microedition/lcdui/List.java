package javax.microedition.lcdui;

import java.util.Vector;

public class List extends Screen {
  public static final int EXCLUSIVE = 1, IMPLICIT = 3;
  public static final Command SELECT_COMMAND = new Command("Select", Command.ITEM, 0);

  private final Vector strings = new Vector(), images = new Vector();
  private final int type;
  private int selected, first;

  public List(String title, int type) {
    if (type != IMPLICIT && type != EXCLUSIVE) throw new IllegalArgumentException();
    this.type = type;
    setTitle(title);
  }
  public List(String title, int type, String[] strings, Image[] images) {
    this(title, type);
    if (images != null && images.length != strings.length) throw new IllegalArgumentException();
    for (int i = 0; i < strings.length; i++) append(strings[i], images != null ? images[i] : null);
  }
  public int append(String text, Image image) {
    if (text == null) throw new NullPointerException();
    int index = strings.size();
    strings.addElement(text);
    images.addElement(image);
    invalidate();
    return index;
  }
  public String getString(int index) { return (String) strings.elementAt(index); }
  public int getSelectedIndex() { return strings.isEmpty() ? -1 : selected; }
  public void setSelectedIndex(int index, boolean state) {
    if (index < 0 || index >= strings.size()) throw new IndexOutOfBoundsException();
    if (state) {
      selected = index;
      invalidate();
    }
  }
  public Command softCommand(boolean left) {
    if (type == IMPLICIT && !strings.isEmpty())
      return left ? SELECT_COMMAND : super.softCommand(true);
    return super.softCommand(left);
  }
  public void key(int code, boolean down) {
    if (!down || strings.isEmpty()) return;
    int action = Canvas.actionOf(code);
    if (action == Canvas.UP) setSelectedIndex((selected + strings.size() - 1) % strings.size(), true);
    if (action == Canvas.DOWN) setSelectedIndex((selected + 1) % strings.size(), true);
    if (action == Canvas.FIRE && type == IMPLICIT) fire(SELECT_COMMAND);
  }
  void paintContent(Graphics graphics, int top) {
    int rowHeight = graphics.getFont().getHeight() + 3;
    int visible = Math.max(1, (getHeight() - top) / rowHeight);
    first = Math.min(selected, Math.max(first, selected - visible + 1));
    for (int row = 0; row < visible && first + row < strings.size(); row++) {
      int index = first + row, y = top + row * rowHeight;
      if (index == selected) {
        graphics.setColor(0);
        graphics.fillRect(0, y, getWidth(), rowHeight);
      }
      graphics.setColor(index == selected ? 0xFFFFFF : 0);
      Image image = (Image) images.elementAt(index);
      if (image != null) graphics.drawImage(image, 2, y, Graphics.TOP | Graphics.LEFT);
      graphics.drawString(getString(index), image == null ? 2 : image.getWidth() + 4, y + 1,
                          Graphics.TOP | Graphics.LEFT);
    }
  }
}
