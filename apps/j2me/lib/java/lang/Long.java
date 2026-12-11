package java.lang;

public final class Long {
  public static final long MIN_VALUE = 0x8000000000000000L, MAX_VALUE = 0x7fffffffffffffffL;
  private final long value;
  public Long(long v) { value = v; }
  public static Long valueOf(long v) { return new Long(v); }
  public long longValue() { return value; }
  public int intValue() { return (int) value; }
  public float floatValue() { return value; }
  public double doubleValue() { return value; }
  public boolean equals(Object o) { return o instanceof Long && ((Long) o).value == value; }
  public int hashCode() { return (int) (value ^ (value >>> 32)); }
  public String toString() { return toString(value); }
  public static String toString(long i) { return toString(i, 10); }
  public static String toString(long i, int radix) {
    if (radix < 2 || radix > 36) radix = 10;
    if (i == 0) return "0";
    char[] b = new char[65];
    int p = 65;
    boolean neg = i < 0;
    if (!neg) i = -i;
    while (i != 0) {
      b[--p] = Character.forDigit((int) -(i % radix), radix);
      i /= radix;
    }
    if (neg) b[--p] = '-';
    return new String(b, p, 65 - p);
  }
  public static long parseLong(String s) throws NumberFormatException { return parseLong(s, 10); }
  public static long parseLong(String s, int radix) throws NumberFormatException {
    if (s == null || radix < 2 || radix > 36) throw new NumberFormatException(s);
    int n = s.length(), i = 0;
    if (n == 0) throw new NumberFormatException(s);
    boolean neg = false;
    char c0 = s.charAt(0);
    if (c0 == '-' || c0 == '+') {
      neg = c0 == '-';
      if (++i == n) throw new NumberFormatException(s);
    }
    long r = 0, limit = neg ? MIN_VALUE : -MAX_VALUE, min = limit / radix;
    for (; i < n; i++) {
      int d = Character.digit(s.charAt(i), radix);
      if (d < 0 || r < min) throw new NumberFormatException(s);
      r *= radix;
      if (r < limit + d) throw new NumberFormatException(s);
      r -= d;
    }
    return neg ? r : -r;
  }
}
