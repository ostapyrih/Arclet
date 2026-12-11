package java.lang;

public final class StringBuilder extends AbstractStringBuilder {
  public StringBuilder() { super(16); }
  public StringBuilder(int cap) { super(cap); }
  public StringBuilder(String s) { super(s.length() + 16); add(s); }
  public StringBuilder append(Object o) { add(String.valueOf(o)); return this; }
  public StringBuilder append(String s) { add(s); return this; }
  public StringBuilder append(char[] c) { add(new String(c)); return this; }
  public StringBuilder append(char[] c, int off, int n) { add(new String(c, off, n)); return this; }
  public StringBuilder append(boolean b) { add(b ? "true" : "false"); return this; }
  public StringBuilder append(char c) { addChar(c); return this; }
  public StringBuilder append(int i) { add(Integer.toString(i)); return this; }
  public StringBuilder append(long l) { add(Long.toString(l)); return this; }
  public StringBuilder append(float f) { add(Float.toString(f)); return this; }
  public StringBuilder append(double d) { add(Double.toString(d)); return this; }
  public StringBuilder insert(int at, Object o) { insertAt(at, String.valueOf(o)); return this; }
  public StringBuilder insert(int at, String s) { insertAt(at, s); return this; }
  public StringBuilder insert(int at, char[] c) { insertAt(at, new String(c)); return this; }
  public StringBuilder insert(int at, boolean b) { insertAt(at, b ? "true" : "false"); return this; }
  public StringBuilder insert(int at, char c) { insertAt(at, String.valueOf(c)); return this; }
  public StringBuilder insert(int at, int i) { insertAt(at, Integer.toString(i)); return this; }
  public StringBuilder insert(int at, long l) { insertAt(at, Long.toString(l)); return this; }
  public StringBuilder insert(int at, float f) { insertAt(at, Float.toString(f)); return this; }
  public StringBuilder insert(int at, double d) { insertAt(at, Double.toString(d)); return this; }
  public StringBuilder delete(int b, int e) { removeRange(b, e); return this; }
  public StringBuilder deleteCharAt(int i) {
    if (i < 0 || i >= count) throw new StringIndexOutOfBoundsException(i);
    removeRange(i, i + 1);
    return this;
  }
  public StringBuilder reverse() { reverseChars(); return this; }
}
