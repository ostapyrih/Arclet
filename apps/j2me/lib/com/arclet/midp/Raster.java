package com.arclet.midp;

// Drawing into 8-bit RGB332 pixel arrays (midp/natives.cpp). Coordinates are already
// translated; clip is x0, y0, x1, y1 (exclusive) inside the target.
public final class Raster {
  private Raster() {}
  public static native void fillRect(byte[] px, int w, int h, int cx0, int cy0, int cx1, int cy1, int x, int y,
                                     int rw, int rh, int c);
  public static native void line(byte[] px, int w, int h, int cx0, int cy0, int cx1, int cy1, int x0, int y0,
                                 int x1, int y1, int c, boolean dotted);
  public static native void triangle(byte[] px, int w, int h, int cx0, int cy0, int cx1, int cy1, int x0, int y0,
                                     int x1, int y1, int x2, int y2, int c);
  public static native void arc(byte[] px, int w, int h, int cx0, int cy0, int cx1, int cy1, int x, int y, int aw,
                                int ah, int start, int angle, int c, boolean fill);
  // Positive assets refer to flash. Negative values encode which planes are packed.
  // Mode 0 blends, 1 copies pixels, 2 copies alpha, 3 updates destination alpha.
  public static native void blitImage(byte[] px, int w, int h, int cx0, int cy0, int cx1, int cy1, byte[] src,
                                     byte[] alpha, int sw, int sx, int sy, int rw, int rh, int transform, int dx,
                                     int dy, int asset, int mode);
  public static native int text(byte[] px, int w, int h, int cx0, int cy0, int cx1, int cy1, String s, int off,
                                int len, int x, int y, int font, int c);
  public static native int textWidth(String s, int off, int len, int font);
  public static native int fontHeight(int font);
  public static native int fontBaseline(int font);
  public static native void drawRGB(byte[] px, int w, int h, int cx0, int cy0, int cx1, int cy1, int[] rgb, int off,
                                    int scan, int x, int y, int rw, int rh, boolean alpha);
  public static native void getImageRGB(byte[] px, byte[] alpha, int w, int[] rgb, int off, int scan, int x, int y,
                                       int rw, int rh, int asset);
  public static native void fromRGB(int[] rgb, int w, int h, byte[] px, byte[] alpha);
  public static native byte[] packPlane(byte[] raw);
  // PNG: info[0..2] = width, height, has transparency; false if it is not a PNG we read.
  public static native boolean pngInfo(byte[] data, int off, int len, int[] info);
  public static native int pngResourceInfo(String name, int[] info);
  public static native boolean pngDecode(byte[] data, int off, int len, byte[] px, byte[] alpha);
}
