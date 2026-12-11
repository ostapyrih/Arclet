package java.lang;

public final class String {
  final char[] value;  // the VM reads this field: keep it the first one
  private int hash;

  public String() { value = new char[0]; }
  public String(char[] c) { this(c, 0, c.length); }
  public String(char[] c, int off, int n) {
    if (off < 0 || n < 0 || off > c.length - n) throw new StringIndexOutOfBoundsException();
    value = new char[n];
    System.arraycopy(c, off, value, 0, n);
  }
  public String(String s) { value = s.value; }
  public String(StringBuffer b) { value = b.toString().value; }
  public String(byte[] b) { this(b, 0, b.length); }
  public String(byte[] b, int off, int n) { value = decodeUtf8(b, off, n); }
  public String(byte[] b, String enc) throws java.io.UnsupportedEncodingException { this(b, 0, b.length, enc); }
  public String(byte[] b, int off, int n, String enc) throws java.io.UnsupportedEncodingException {
    if (isLatin1(enc)) {
      value = new char[n];
      for (int i = 0; i < n; i++) value[i] = (char) (b[off + i] & 0xFF);
    } else {
      value = decodeUtf8(b, off, n);
    }
  }
  String(char[] c, boolean share) { value = c; }

  private static boolean isLatin1(String e) {
    String l = e.toLowerCase();
    return l.equals("iso-8859-1") || l.equals("iso8859_1") || l.equals("us-ascii") || l.equals("ascii");
  }
  private static native char[] decodeUtf8(byte[] b, int off, int n);
  private static native byte[] encodeUtf8(char[] c);

  public int length() { return value.length; }
  public char charAt(int i) {
    if (i < 0 || i >= value.length) throw new StringIndexOutOfBoundsException(i);
    return value[i];
  }
  public void getChars(int b, int e, char[] dst, int at) {
    if (b < 0 || e > value.length || b > e) throw new StringIndexOutOfBoundsException();
    System.arraycopy(value, b, dst, at, e - b);
  }
  public byte[] getBytes() { return encodeUtf8(value); }
  public byte[] getBytes(String enc) throws java.io.UnsupportedEncodingException {
    if (!isLatin1(enc)) return encodeUtf8(value);
    byte[] r = new byte[value.length];
    for (int i = 0; i < r.length; i++) r[i] = (byte) (value[i] < 256 ? value[i] : '?');
    return r;
  }
  public char[] toCharArray() {
    char[] c = new char[value.length];
    System.arraycopy(value, 0, c, 0, c.length);
    return c;
  }
  public boolean equals(Object o) {
    if (this == o) return true;
    if (!(o instanceof String)) return false;
    char[] a = value, b = ((String) o).value;
    if (a.length != b.length) return false;
    for (int i = 0; i < a.length; i++)
      if (a[i] != b[i]) return false;
    return true;
  }
  public boolean equalsIgnoreCase(String s) {
    return s != null && s.length() == length() && regionMatches(true, 0, s, 0, length());
  }
  public int hashCode() {
    int h = hash;
    if (h == 0) {
      for (int i = 0; i < value.length; i++) h = 31 * h + value[i];
      hash = h;
    }
    return h;
  }
  public int compareTo(String s) {
    int n = Math.min(value.length, s.value.length);
    for (int i = 0; i < n; i++)
      if (value[i] != s.value[i]) return value[i] - s.value[i];
    return value.length - s.value.length;
  }
  public boolean regionMatches(boolean ic, int to, String o, int oo, int n) {
    if (oo < 0 || to < 0 || to > (long) value.length - n || oo > (long) o.value.length - n) return false;
    for (int i = 0; i < n; i++) {
      char a = value[to + i], b = o.value[oo + i];
      if (a == b) continue;
      if (ic && (Character.toUpperCase(a) == Character.toUpperCase(b) || Character.toLowerCase(a) == Character.toLowerCase(b))) continue;
      return false;
    }
    return true;
  }
  public boolean startsWith(String p, int at) { return regionMatches(false, at, p, 0, p.length()); }
  public boolean startsWith(String p) { return startsWith(p, 0); }
  public boolean endsWith(String s) { return startsWith(s, value.length - s.value.length); }
  public int indexOf(int ch) { return indexOf(ch, 0); }
  public int indexOf(int ch, int from) {
    for (int i = Math.max(from, 0); i < value.length; i++)
      if (value[i] == ch) return i;
    return -1;
  }
  public int lastIndexOf(int ch) { return lastIndexOf(ch, value.length - 1); }
  public int lastIndexOf(int ch, int from) {
    for (int i = Math.min(from, value.length - 1); i >= 0; i--)
      if (value[i] == ch) return i;
    return -1;
  }
  public int indexOf(String s) { return indexOf(s, 0); }
  public int indexOf(String s, int from) {
    for (int i = Math.max(from, 0); i <= value.length - s.value.length; i++)
      if (startsWith(s, i)) return i;
    return -1;
  }
  public int lastIndexOf(String s) {
    for (int i = value.length - s.value.length; i >= 0; i--)
      if (startsWith(s, i)) return i;
    return -1;
  }
  public String substring(int b) { return substring(b, value.length); }
  public String substring(int b, int e) {
    if (b < 0 || e > value.length || b > e) throw new StringIndexOutOfBoundsException();
    if (b == 0 && e == value.length) return this;
    return new String(value, b, e - b);
  }
  public String concat(String s) {
    if (s.value.length == 0) return this;
    char[] c = new char[value.length + s.value.length];
    System.arraycopy(value, 0, c, 0, value.length);
    System.arraycopy(s.value, 0, c, value.length, s.value.length);
    return new String(c, true);
  }
  public String replace(char a, char b) {
    if (indexOf(a) < 0) return this;
    char[] c = toCharArray();
    for (int i = 0; i < c.length; i++)
      if (c[i] == a) c[i] = b;
    return new String(c, true);
  }
  public String toLowerCase() {
    char[] c = toCharArray();
    for (int i = 0; i < c.length; i++) c[i] = Character.toLowerCase(c[i]);
    return new String(c, true);
  }
  public String toUpperCase() {
    char[] c = toCharArray();
    for (int i = 0; i < c.length; i++) c[i] = Character.toUpperCase(c[i]);
    return new String(c, true);
  }
  public String trim() {
    int b = 0, e = value.length;
    while (b < e && value[b] <= ' ') b++;
    while (e > b && value[e - 1] <= ' ') e--;
    return substring(b, e);
  }
  public String toString() { return this; }
  public native String intern();

  public static String valueOf(Object o) { return o == null ? "null" : o.toString(); }
  public static String valueOf(char[] c) { return new String(c); }
  public static String valueOf(char[] c, int off, int n) { return new String(c, off, n); }
  public static String valueOf(boolean b) { return b ? "true" : "false"; }
  public static String valueOf(char c) { return new String(new char[] {c}, true); }
  public static String valueOf(int i) { return Integer.toString(i); }
  public static String valueOf(long l) { return Long.toString(l); }
  public static String valueOf(float f) { return Float.toString(f); }
  public static String valueOf(double d) { return Double.toString(d); }
}
