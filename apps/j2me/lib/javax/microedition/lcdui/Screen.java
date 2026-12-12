package javax.microedition.lcdui;

import com.arclet.midp.Host;

public abstract class Screen extends Displayable {
  private boolean dirty = true;

  // A square phone canvas can be letterboxed on the 128x64 mono OLED.
  // High-level menus can lay out text directly in physical pixels instead.
  public int getHeight() {
    int h = super.getHeight();
    return h == 128 && getWidth() == 128 && !Host.isColor() ? 64 : h;
  }

  public void setTitle(String title) {
    super.setTitle(title);
    invalidate();
  }
  final void invalidate() { dirty = true; }
  void shown() { invalidate(); }
  void servicePending() {
    if (!dirty) return;
    dirty = false;
    Image image = Display.screen();
    Graphics graphics = image.getGraphics();
    graphics.setColor(0xFFFFFF);
    graphics.fillRect(0, 0, image.width, image.height);
    graphics.setColor(0);
    int top = 1;
    String title = getTitle();
    if (title != null && title.length() != 0) {
      graphics.drawString(title, 2, top, Graphics.TOP | Graphics.LEFT);
      top += graphics.getFont().getHeight() + 2;
      graphics.drawLine(0, top, image.width - 1, top);
      top += 2;
    }
    paintContent(graphics, top);
    Host.present(image.pixels, image.width, getHeight());
  }

  void paintContent(Graphics graphics, int top) {}
}
