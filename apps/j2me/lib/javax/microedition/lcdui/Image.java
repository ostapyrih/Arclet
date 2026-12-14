package javax.microedition.lcdui;

import com.arclet.midp.Raster;
import java.io.IOException;
import java.io.InputStream;

// Pixels are 8-bit RGB332; alpha is a 0/1 mask, or null for opaque images.
public class Image {
  final int width, height;
  final byte[] pixels;
  byte[] alpha;
  final boolean mutable;
  final int asset;
  private final boolean transparent;
  private static int discardedMaskBytes;
  private static final boolean PACK_IMAGES = "1".equals(System.getProperty("arclet.midp.imageCompression"));

  // Drawing can cover transparent pixels, but cannot turn an opaque pixel
  // transparent again. Small atlas tiles often become opaque on the first blit.
  void discardOpaqueTileMask() {
    byte[] mask = alpha;
    if (mask == null || mask.length > 256) return;
    for (int i = 0; i < mask.length; i++)
      if (mask[i] == 0) return;
    discardedMaskBytes += mask.length;
    alpha = null;
    mask = null;
    // Reclaim batches while tiles are being built, before subsequent live
    // allocations fragment the space needed for a contiguous framebuffer.
    if (discardedMaskBytes >= 1024) {
      discardedMaskBytes = 0;
      Runtime runtime = Runtime.getRuntime();
      if (runtime.freeMemory() < 64 * 1024) runtime.gc();
    }
  }

  private Image(int w, int h, byte[] px, byte[] a, boolean m) {
    this(w, h, px, a, m, 0, a != null);
  }
  private static Image immutable(int w, int h, byte[] px, byte[] alpha) {
    if (!PACK_IMAGES) return new Image(w, h, px, alpha, false);
    byte[] packedPixels = Raster.packPlane(px);
    byte[] packedAlpha = alpha == null ? null : Raster.packPlane(alpha);
    int packed = (packedPixels != null ? 1 : 0) | (packedAlpha != null ? 2 : 0);
    return new Image(w, h, packedPixels != null ? packedPixels : px, packedAlpha != null ? packedAlpha : alpha,
                     false, -packed, alpha != null);
  }
  private Image(int w, int h, byte[] px, byte[] a, boolean m, int asset, boolean transparent) {
    width = w;
    height = h;
    pixels = px;
    alpha = a;
    mutable = m;
    this.asset = asset;
    this.transparent = transparent;
  }
  public static Image createImage(int w, int h) {
    return createMutableImage(w, h, 0xFFFFFFFF);
  }
  public static Image createMutableImage(int w, int h, int argb) {
    if (w <= 0 || h <= 0) throw new IllegalArgumentException();
    byte[] px = new byte[w * h];
    byte color = (byte) Graphics.pack(argb);
    if (color != 0)
      for (int i = 0; i < px.length; i++) px[i] = color;
    return new Image(w, h, px, (argb >>> 24) < 128 ? new byte[px.length] : null, true);
  }
  public static Image createImage(Image src) {
    if (!src.mutable) return src;
    return createImage(src, 0, 0, src.width, src.height, 0);
  }
  public static Image createImage(String name) throws IOException {
    int[] info = new int[3];
    int asset = Raster.pngResourceInfo(name, info);
    if (asset != 0) return new Image(info[0], info[1], null, null, false, asset, info[2] != 0);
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
    return immutable(info[0], info[1], px, a);
  }
  public static Image createImage(Image src, int x, int y, int w, int h, int transform) {
    if (x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > src.width || y + h > src.height)
      throw new IllegalArgumentException();
    boolean turn = transform == 5 || transform == 6 || transform == 4 || transform == 7;
    int dw = turn ? h : w, dh = turn ? w : h;
    byte[] px = new byte[dw * dh];
    byte[] a = null;
    if (src.asset != 0 ? src.transparent : src.alpha != null) {
      a = new byte[dw * dh];
      Raster.blitImage(a, dw, dh, 0, 0, dw, dh, src.pixels, src.alpha, src.width, x, y, w, h,
                       transform, 0, 0, src.asset, 2);
    }
    Raster.blitImage(px, dw, dh, 0, 0, dw, dh, src.pixels, src.alpha, src.width, x, y, w, h,
                     transform, 0, 0, src.asset, 1);
    return immutable(dw, dh, px, a);
  }
  public static Image createRGBImage(int[] rgb, int w, int h, boolean processAlpha) {
    if (w <= 0 || h <= 0) throw new IllegalArgumentException();
    if (rgb.length < w * h) throw new ArrayIndexOutOfBoundsException();
    byte[] px = new byte[w * h];
    byte[] a = processAlpha ? new byte[w * h] : null;
    Raster.fromRGB(rgb, w, h, px, a);
    return immutable(w, h, px, a);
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
    Raster.getImageRGB(pixels, alpha, width, rgb, off, scan, x, y, w, h, asset);
  }
  public byte[] pixelsForHost() {
    if (asset >= 0 || (-asset & 1) == 0) return pixels;
    byte[] raw = new byte[width * height];
    Raster.blitImage(raw, width, height, 0, 0, width, height, pixels, alpha, width, 0, 0, width, height,
                     0, 0, 0, asset, 1);
    return raw;
  }
}
