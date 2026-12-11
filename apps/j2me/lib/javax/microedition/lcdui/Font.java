package javax.microedition.lcdui;

import com.arclet.midp.Raster;

// The console's own fonts: small 4x6, medium 5x7, large 8x16.
public final class Font {
  public static final int FACE_SYSTEM = 0, FACE_MONOSPACE = 32, FACE_PROPORTIONAL = 64;
  public static final int STYLE_PLAIN = 0, STYLE_BOLD = 1, STYLE_ITALIC = 2, STYLE_UNDERLINED = 4;
  public static final int SIZE_SMALL = 8, SIZE_MEDIUM = 0, SIZE_LARGE = 16;
  public static final int FONT_STATIC_TEXT = 0, FONT_INPUT_TEXT = 1;
  private static Font def;
  private final int face, style, size;
  final int id;  // 0 small, 1 medium, 2 large; | 4 bold, | 8 underlined

  private Font(int face, int style, int size) {
    this.face = face;
    this.style = style;
    this.size = size;
    id = (size == SIZE_SMALL ? 0 : size == SIZE_LARGE ? 2 : 1) | ((style & STYLE_BOLD) != 0 ? 4 : 0) |
         ((style & STYLE_UNDERLINED) != 0 ? 8 : 0);
  }
  public static Font getDefaultFont() {
    if (def == null) def = new Font(FACE_SYSTEM, STYLE_PLAIN, SIZE_MEDIUM);
    return def;
  }
  public static Font getFont(int which) { return getDefaultFont(); }
  public static Font getFont(int face, int style, int size) {
    if ((face != FACE_SYSTEM && face != FACE_MONOSPACE && face != FACE_PROPORTIONAL) ||
        (size != SIZE_SMALL && size != SIZE_MEDIUM && size != SIZE_LARGE) || (style & ~7) != 0)
      throw new IllegalArgumentException();
    return new Font(face, style, size);
  }
  public int getFace() { return face; }
  public int getStyle() { return style; }
  public int getSize() { return size; }
  public boolean isPlain() { return style == 0; }
  public boolean isBold() { return (style & STYLE_BOLD) != 0; }
  public boolean isItalic() { return (style & STYLE_ITALIC) != 0; }
  public boolean isUnderlined() { return (style & STYLE_UNDERLINED) != 0; }
  public int getHeight() { return Raster.fontHeight(id); }
  public int getBaselinePosition() { return Raster.fontBaseline(id); }
  public int charWidth(char c) { return Raster.textWidth(String.valueOf(c), 0, 1, id); }
  public int charsWidth(char[] c, int off, int n) { return Raster.textWidth(new String(c, off, n), 0, n, id); }
  public int stringWidth(String s) { return Raster.textWidth(s, 0, s.length(), id); }
  public int substringWidth(String s, int off, int n) {
    if (off < 0 || n < 0 || off + n > s.length()) throw new StringIndexOutOfBoundsException();
    return Raster.textWidth(s, off, n, id);
  }
}
