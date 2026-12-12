package javax.microedition.lcdui;

import com.arclet.midp.Raster;

public class Graphics {
  public static final int HCENTER = 1, VCENTER = 2, LEFT = 4, RIGHT = 8, TOP = 16, BOTTOM = 32, BASELINE = 64;
  public static final int SOLID = 0, DOTTED = 1;
  private final Image img;
  private final byte[] px;
  private final int w, h;
  private int tx, ty;
  private int cx0, cy0, cx1, cy1;  // clip in image coordinates, x1 / y1 exclusive
  private int rgb, c;              // colour as 0xRRGGBB and as RGB332
  private int stroke;
  private Font font = Font.getDefaultFont();

  Graphics(Image i) {
    img = i;
    px = i.pixels;
    w = i.width;
    h = i.height;
    cx1 = w;
    cy1 = h;
  }
  static int pack(int rgb) {
    return ((rgb >> 16) & 0xE0) | ((rgb >> 11) & 0x1C) | ((rgb >> 6) & 0x03);
  }

  public void translate(int x, int y) {
    tx += x;
    ty += y;
  }
  public int getTranslateX() { return tx; }
  public int getTranslateY() { return ty; }
  public int getColor() { return rgb; }
  public int getRedComponent() { return (rgb >> 16) & 0xFF; }
  public int getGreenComponent() { return (rgb >> 8) & 0xFF; }
  public int getBlueComponent() { return rgb & 0xFF; }
  public int getGrayScale() { return (getRedComponent() * 77 + getGreenComponent() * 151 + getBlueComponent() * 28) >> 8; }
  public void setColor(int r, int g, int b) {
    if (((r | g | b) & ~0xFF) != 0) throw new IllegalArgumentException();
    setColor((r << 16) | (g << 8) | b);
  }
  public void setColor(int v) {
    rgb = v & 0xFFFFFF;
    c = pack(rgb);
  }
  public void setGrayScale(int v) { setColor(v, v, v); }
  public int getDisplayColor(int v) {
    int p = pack(v);
    return (((p >> 5) * 255 / 7) << 16) | ((((p >> 2) & 7) * 255 / 7) << 8) | ((p & 3) * 85);
  }
  public Font getFont() { return font; }
  public void setFont(Font f) { font = f != null ? f : Font.getDefaultFont(); }
  public int getStrokeStyle() { return stroke; }
  public void setStrokeStyle(int s) {
    if (s != SOLID && s != DOTTED) throw new IllegalArgumentException();
    stroke = s;
  }

  public int getClipX() { return cx0 - tx; }
  public int getClipY() { return cy0 - ty; }
  public int getClipWidth() { return cx1 - cx0; }
  public int getClipHeight() { return cy1 - cy0; }
  public void setClip(int x, int y, int cw, int ch) {
    x += tx;
    y += ty;
    cx0 = Math.max(0, x);
    cy0 = Math.max(0, y);
    cx1 = Math.min(w, x + cw);
    cy1 = Math.min(h, y + ch);
    if (cx1 < cx0) cx1 = cx0;
    if (cy1 < cy0) cy1 = cy0;
  }
  public void clipRect(int x, int y, int cw, int ch) {
    x += tx;
    y += ty;
    cx0 = Math.max(cx0, x);
    cy0 = Math.max(cy0, y);
    cx1 = Math.min(cx1, x + cw);
    cy1 = Math.min(cy1, y + ch);
    if (cx1 < cx0) cx1 = cx0;
    if (cy1 < cy0) cy1 = cy0;
  }

  public void fillRect(int x, int y, int rw, int rh) {
    if (rw <= 0 || rh <= 0) return;
    Raster.fillRect(px, w, h, cx0, cy0, cx1, cy1, x + tx, y + ty, rw, rh, c);
    if (img.alpha != null) {
      Raster.fillRect(img.alpha, w, h, cx0, cy0, cx1, cy1, x + tx, y + ty, rw, rh, 1);
      img.discardOpaqueTileMask();
    }
  }
  public void drawLine(int x0, int y0, int x1, int y1) {
    Raster.line(px, w, h, cx0, cy0, cx1, cy1, x0 + tx, y0 + ty, x1 + tx, y1 + ty, c, stroke == DOTTED);
  }
  public void drawRect(int x, int y, int rw, int rh) {
    if (rw < 0 || rh < 0) return;
    if (rw == 0 || rh == 0) {
      drawLine(x, y, x + rw, y + rh);
      return;
    }
    drawLine(x, y, x + rw - 1, y);
    drawLine(x + rw, y, x + rw, y + rh - 1);
    drawLine(x + rw, y + rh, x + 1, y + rh);
    drawLine(x, y + rh, x, y + 1);
  }
  public void drawRoundRect(int x, int y, int rw, int rh, int aw, int ah) {
    if (rw < 0 || rh < 0) return;
    aw = Math.min(Math.abs(aw), rw);
    ah = Math.min(Math.abs(ah), rh);
    int ax = aw / 2, ay = ah / 2;
    drawLine(x + ax, y, x + rw - ax, y);
    drawLine(x + ax, y + rh, x + rw - ax, y + rh);
    drawLine(x, y + ay, x, y + rh - ay);
    drawLine(x + rw, y + ay, x + rw, y + rh - ay);
    drawArc(x, y, aw, ah, 90, 90);
    drawArc(x + rw - aw, y, aw, ah, 0, 90);
    drawArc(x, y + rh - ah, aw, ah, 180, 90);
    drawArc(x + rw - aw, y + rh - ah, aw, ah, 270, 90);
  }
  public void fillRoundRect(int x, int y, int rw, int rh, int aw, int ah) {
    if (rw <= 0 || rh <= 0) return;
    aw = Math.min(Math.abs(aw), rw);
    ah = Math.min(Math.abs(ah), rh);
    int ax = aw / 2, ay = ah / 2;
    fillRect(x + ax, y, rw - 2 * ax, rh);
    fillRect(x, y + ay, rw, rh - 2 * ay);
    fillArc(x, y, aw, ah, 90, 90);
    fillArc(x + rw - aw, y, aw, ah, 0, 90);
    fillArc(x, y + rh - ah, aw, ah, 180, 90);
    fillArc(x + rw - aw, y + rh - ah, aw, ah, 270, 90);
  }
  public void drawArc(int x, int y, int aw, int ah, int start, int angle) {
    Raster.arc(px, w, h, cx0, cy0, cx1, cy1, x + tx, y + ty, aw, ah, start, angle, c, false);
  }
  public void fillArc(int x, int y, int aw, int ah, int start, int angle) {
    Raster.arc(px, w, h, cx0, cy0, cx1, cy1, x + tx, y + ty, aw, ah, start, angle, c, true);
  }
  public void fillTriangle(int x0, int y0, int x1, int y1, int x2, int y2) {
    Raster.triangle(px, w, h, cx0, cy0, cx1, cy1, x0 + tx, y0 + ty, x1 + tx, y1 + ty, x2 + tx, y2 + ty, c);
  }

  public void drawString(String s, int x, int y, int anchor) { drawSubstring(s, 0, s.length(), x, y, anchor); }
  public void drawSubstring(String s, int off, int n, int x, int y, int anchor) {
    if (off < 0 || n < 0 || off + n > s.length()) throw new StringIndexOutOfBoundsException();
    if (anchor == 0) anchor = TOP | LEFT;
    int tw = Raster.textWidth(s, off, n, font.id);
    if ((anchor & HCENTER) != 0) x -= tw / 2;
    else if ((anchor & RIGHT) != 0) x -= tw;
    if ((anchor & BOTTOM) != 0) y -= font.getHeight();
    else if ((anchor & BASELINE) != 0) y -= font.getBaselinePosition();
    Raster.text(px, w, h, cx0, cy0, cx1, cy1, s, off, n, x + tx, y + ty, font.id, c);
  }
  public void drawChar(char ch, int x, int y, int anchor) { drawString(String.valueOf(ch), x, y, anchor); }
  public void drawChars(char[] d, int off, int n, int x, int y, int anchor) {
    drawString(new String(d, off, n), x, y, anchor);
  }

  public void drawImage(Image i, int x, int y, int anchor) {
    if (i == null) throw new NullPointerException();
    drawRegion(i, 0, 0, i.width, i.height, 0, x, y, anchor);
  }
  public void drawRegion(Image i, int sx, int sy, int rw, int rh, int transform, int x, int y, int anchor) {
    if (i == null) throw new NullPointerException();
    if (i == img) throw new IllegalArgumentException();
    if (sx < 0 || sy < 0 || rw < 0 || rh < 0 || sx + rw > i.width || sy + rh > i.height || transform < 0 || transform > 7)
      throw new IllegalArgumentException();
    boolean turn = transform == 5 || transform == 6 || transform == 4 || transform == 7;
    int dw = turn ? rh : rw, dh = turn ? rw : rh;
    if (anchor == 0) anchor = TOP | LEFT;
    if ((anchor & HCENTER) != 0) x -= dw / 2;
    else if ((anchor & RIGHT) != 0) x -= dw;
    if ((anchor & VCENTER) != 0) y -= dh / 2;
    else if ((anchor & BOTTOM) != 0) y -= dh;
    Raster.blitImage(px, w, h, cx0, cy0, cx1, cy1, i.pixels, i.alpha, i.width, sx, sy, rw, rh, transform,
                     x + tx, y + ty, i.asset, 0);
    if (img.alpha != null) {
      Raster.blitImage(img.alpha, w, h, cx0, cy0, cx1, cy1, i.pixels, i.alpha, i.width, sx, sy, rw, rh,
                       transform, x + tx, y + ty, i.asset, 3);
      img.discardOpaqueTileMask();
    }
  }
  public void copyArea(int sx, int sy, int rw, int rh, int x, int y, int anchor) {
    if (!img.mutable) throw new IllegalStateException();
    Image copy = Image.createImage(img, sx + tx, sy + ty, rw, rh, 0);
    drawImage(copy, x, y, anchor);
  }
  public void drawRGB(int[] rgb, int off, int scan, int x, int y, int rw, int rh, boolean alpha) {
    if (rw <= 0 || rh <= 0) return;
    Raster.drawRGB(px, w, h, cx0, cy0, cx1, cy1, rgb, off, scan, x + tx, y + ty, rw, rh, alpha);
  }
}
