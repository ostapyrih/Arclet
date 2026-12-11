package java.lang;

public final class Byte {
  public static final byte MIN_VALUE = (byte) -128, MAX_VALUE = (byte) 127;
  private final byte value;
  public Byte(byte v) { value = v; }
  public byte byteValue() { return value; }
  public int intValue() { return value; }
  public boolean equals(Object o) { return o instanceof Byte && ((Byte) o).value == value; }
  public int hashCode() { return value; }
  public String toString() { return Integer.toString(value); }
  public static byte parseByte(String s) throws NumberFormatException { return parseByte(s, 10); }
  public static byte parseByte(String s, int radix) throws NumberFormatException {
    int v = Integer.parseInt(s, radix);
    if (v < MIN_VALUE || v > MAX_VALUE) throw new NumberFormatException(s);
    return (byte) v;
  }
}
