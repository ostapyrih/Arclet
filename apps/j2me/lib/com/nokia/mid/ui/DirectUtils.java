package com.nokia.mid.ui;

import javax.microedition.lcdui.Graphics;
import javax.microedition.lcdui.Image;

public final class DirectUtils {
  private DirectUtils() {}

  public static Image createImage(int width, int height, int argb) {
    return Image.createMutableImage(width, height, argb);
  }

  public static DirectGraphics getDirectGraphics(Graphics graphics) {
    if (graphics == null) throw new NullPointerException();
    return new NokiaGraphics(graphics);
  }

  private static final class NokiaGraphics implements DirectGraphics {
    private final Graphics graphics;
    NokiaGraphics(Graphics graphics) { this.graphics = graphics; }

    public void drawImage(Image image, int x, int y, int anchor, int manipulation) {
      // The Nokia API rotates counter-clockwise; MIDP Sprite rotates clockwise.
      int rotation = manipulation & ~(FLIP_HORIZONTAL | FLIP_VERTICAL);
      int flips = manipulation & (FLIP_HORIZONTAL | FLIP_VERTICAL);
      if (flips == FLIP_VERTICAL || flips == (FLIP_HORIZONTAL | FLIP_VERTICAL))
        rotation = (rotation + 180) % 360;
      boolean mirror = flips == FLIP_HORIZONTAL || flips == FLIP_VERTICAL;
      int transform;
      switch (rotation) {
        case 0: transform = mirror ? 2 : 0; break;
        case 90: transform = mirror ? 4 : 6; break;
        case 180: transform = mirror ? 1 : 3; break;
        case 270: transform = mirror ? 7 : 5; break;
        default: throw new IllegalArgumentException();
      }
      graphics.drawRegion(image, 0, 0, image.getWidth(), image.getHeight(), transform, x, y, anchor);
    }
  }
}
