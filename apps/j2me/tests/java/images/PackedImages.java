package images;

import com.arclet.midp.Raster;
import javax.microedition.lcdui.Graphics;
import javax.microedition.lcdui.Image;
import javax.microedition.midlet.MIDlet;

public class PackedImages extends MIDlet {
  private static void check(boolean ok) {
    if (!ok) throw new IllegalStateException("packed image mismatch");
  }

  protected void startApp() {
    int w = 17, h = 19;
    int[] rgb = new int[w * h];
    byte[] raw = new byte[128];
    for (int i = 0; i < raw.length; i++) raw[i] = (byte) i;
    check(Raster.packPlane(raw) == null);
    check(Raster.packPlane(new byte[129]).length < 129);

    // Exact RGB332 colors, mixed opacity, multiple blocks and a partial tail.
    for (int y = 0; y < h; y++)
      for (int x = 0; x < w; x++) {
        int i = y * w + x;
        int color = x < 8 ? 0xFF0000 : 0x00FF00;
        if (i < 128) color = ((i & 224) >>> 5) * 255 / 7 << 16
                            | ((i & 28) >>> 2) * 255 / 7 << 8 | (i & 3) * 85;
        rgb[i] = color | (y % 3 == 0 ? 0 : 0xFF000000);
      }
    Image image = Image.createRGBImage(rgb, w, h, true);
    Image rotated = Image.createImage(image, 0, 0, w, h, 5);
    Image target = Image.createImage(h, w);
    target.getGraphics().drawRegion(image, 0, 0, w, h, 5, 0, 0, Graphics.TOP | Graphics.LEFT);
    System.gc();
    int[] actual = new int[rgb.length];
    image.getRGB(actual, 0, w, 0, 0, w, h);
    check(image.pixelsForHost().length == rgb.length);
    for (int i = 0; i < rgb.length; i++) check(rgb[i] == actual[i]);
    rotated.getRGB(actual, 0, h, 0, 0, h, w);
    for (int y = 0; y < w; y++)
      for (int x = 0; x < h; x++) check(actual[y * h + x] == rgb[(h - 1 - x) * w + y]);
    target.getRGB(actual, 0, h, 0, 0, h, w);
    for (int y = 0; y < w; y++)
      for (int x = 0; x < h; x++) {
        int pixel = rgb[(h - 1 - x) * w + y];
        check(actual[y * h + x] == (pixel >>> 24 == 0 ? 0xFFFFFFFF : pixel));
      }
    System.out.println("packed images OK");
    notifyDestroyed();
  }

  protected void pauseApp() {}
  protected void destroyApp(boolean unconditional) {}
}
