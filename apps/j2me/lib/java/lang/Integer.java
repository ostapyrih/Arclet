package java.lang;

public final class Integer {
  public static final int MIN_VALUE = 0x80000000, MAX_VALUE = 0x7fffffff;
  private final int value;
  public Integer(int v) { value = v; }
  public static Integer valueOf(int v) { return new Integer(v); }
  public int intValue() { return value; }
  public byte byteValue() { return (byte) value; }
  public short shortValue() { return (short) value; }
  public long longValue() { return value; }
  public float floatValue() { return value; }
  public double doubleValue() { return value; }
  public boolean equals(Object o) { return o instanceof Integer && ((Integer) o).value == value; }
  public int hashCode() { return value; }
  public String toString() { return toString(value); }

  public static String toString(int i) { return toString(i, 10); }
  public static String toString(int i, int radix) {
    if (radix < 2 || radix > 36) radix = 10;
    if (i == 0) return "0";
    char[] b = new char[33];
    int p = 33;
    boolean neg = i < 0;
    if (!neg) i = -i;  // work with negatives: MIN_VALUE has no positive
    while (i != 0) {
      b[--p] = Character.forDigit(-(i % radix), radix);
      i /= radix;
    }
    if (neg) b[--p] = '-';
    return new String(b, p, 33 - p);
  }
  private static String unsigned(int i, int shift) {
    char[] b = new char[32];
    int p = 32, mask = (1 << shift) - 1;
    do {
      b[--p] = Character.forDigit(i & mask, 1 << shift);
      i >>>= shift;
    } while (i != 0);
    return new String(b, p, 32 - p);
  }
  public static String toHexString(int i) { return unsigned(i, 4); }
  public static String toOctalString(int i) { return unsigned(i, 3); }
  public static String toBinaryString(int i) { return unsigned(i, 1); }

  public static int parseInt(String s) throws NumberFormatException { return parseInt(s, 10); }
  public static int parseInt(String s, int radix) throws NumberFormatException {
    long v = Long.parseLong(s, radix);
    if (v < MIN_VALUE || v > MAX_VALUE) throw new NumberFormatException(s);
    return (int) v;
  }
  public static Integer valueOf(String s) throws NumberFormatException { return new Integer(parseInt(s)); }
  public static Integer valueOf(String s, int radix) throws NumberFormatException { return new Integer(parseInt(s, radix)); }
}
