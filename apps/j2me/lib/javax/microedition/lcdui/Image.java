package javax.microedition.lcdui;

import com.arclet.midp.Raster;
import java.io.IOException;
import java.io.InputStream;

// Pixels are 8-bit RGB332; alpha is a 0/1 mask, or null for opaque images.
public class Image {
  final int width, height;
  final byte[] pixels;
  final byte[] alpha;
  final boolean mutable;

  private Image(int w, int h, byte[] px, byte[] a, boolean m) {
    width = w;
    height = h;
    pixels = px;
    alpha = a;
    mutable = m;
  }
  public static Image createImage(int w, int h) {
    if (w <= 0 || h <= 0) throw new IllegalArgumentException();
    byte[] px = new byte[w * h];
    for (int i = 0; i < px.length; i++) px[i] = (byte) 0xFF;  // white
    return new Image(w, h, px, null, true);
  }
  public static Image createImage(Image src) {
    if (!src.mutable) return src;
    return createImage(src, 0, 0, src.width, src.height, 0);
  }
  public static Image createImage(String name) throws IOException {
    InputStream in = Image.class.getResourceAsStream(name.startsWith("/") ? name : "/" + name);
    if (in == null) throw new IOException(name);
    byte[] b = new byte[in.available()];
    in.read(b);
    return createImage(b, 0, b.length);
  }
  public static Image createImage(InputStream in) throws IOException {
    java.io.ByteArrayOutputStream o = new java.io.ByteArrayOutputStream();
    byte[] b = new byte[512];
    for (int n; (n = in.read(b)) > 0;) o.write(b, 0, n);
    b = o.toByteArray();
    return createImage(b, 0, b.length);
  }
  public static Image createImage(byte[] data, int off, int len) {
    if (off < 0 || len < 0 || off + len > data.length) throw new ArrayIndexOutOfBoundsException();
    int[] info = new int[3];
    if (!Raster.pngInfo(data, off, len, info)) throw new IllegalArgumentException("not a PNG image");
    byte[] px = new byte[info[0] * info[1]];
    byte[] a = info[2] != 0 ? new byte[px.length] : null;
    if (!Raster.pngDecode(data, off, len, px, a)) throw new IllegalArgumentException("bad PNG image");
    return new Image(info[0], info[1], px, a, false);
  }
  public static Image createImage(Image src, int x, int y, int w, int h, int transform) {
    if (x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > src.width || y + h > src.height)
      throw new IllegalArgumentException();
    boolean turn = transform == 5 || transform == 6 || transform == 4 || transform == 7;
    int dw = turn ? h : w, dh = turn ? w : h;
    byte[] px = new byte[dw * dh];
    byte[] a = null;
    if (src.alpha != null) {
      a = new byte[dw * dh];
      for (int i = 0; i < a.length; i++) a[i] = 1;
      Raster.blit(a, dw, dh, 0, 0, dw, dh, src.alpha, null, src.width, x, y, w, h, transform, 0, 0);
    }
    Raster.blit(px, dw, dh, 0, 0, dw, dh, src.pixels, null, src.width, x, y, w, h, transform, 0, 0);
    return new Image(dw, dh, px, a, false);
  }
  public static Image createRGBImage(int[] rgb, int w, int h, boolean processAlpha) {
    if (w <= 0 || h <= 0) throw new IllegalArgumentException();
    if (rgb.length < w * h) throw new ArrayIndexOutOfBoundsException();
    byte[] px = new byte[w * h];
    byte[] a = processAlpha ? new byte[w * h] : null;
    Raster.fromRGB(rgb, w, h, px, a);
    return new Image(w, h, px, a, false);
  }
  public Graphics getGraphics() {
    if (!mutable) throw new IllegalStateException();
    return new Graphics(this);
  }
  public int getWidth() { return width; }
  public int getHeight() { return height; }
  public boolean isMutable() { return mutable; }
  public void getRGB(int[] rgb, int off, int scan, int x, int y, int w, int h) {
    if (x < 0 || y < 0 || x + w > width || y + h > height) throw new IllegalArgumentException();
    Raster.getRGB(pixels, alpha, width, rgb, off, scan, x, y, w, h);
  }
  public byte[] pixelsForHost() { return pixels; }
}
