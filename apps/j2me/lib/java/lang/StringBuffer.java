package java.lang;

public final class StringBuffer extends AbstractStringBuilder {
  public StringBuffer() { super(16); }
  public StringBuffer(int cap) { super(cap); }
  public StringBuffer(String s) { super(s.length() + 16); add(s); }
  public StringBuffer append(Object o) { add(String.valueOf(o)); return this; }
  public StringBuffer append(String s) { add(s); return this; }
  public StringBuffer append(char[] c) { add(new String(c)); return this; }
  public StringBuffer append(char[] c, int off, int n) { add(new String(c, off, n)); return this; }
  public StringBuffer append(boolean b) { add(b ? "true" : "false"); return this; }
  public StringBuffer append(char c) { addChar(c); return this; }
  public StringBuffer append(int i) { add(Integer.toString(i)); return this; }
  public StringBuffer append(long l) { add(Long.toString(l)); return this; }
  public StringBuffer append(float f) { add(Float.toString(f)); return this; }
  public StringBuffer append(double d) { add(Double.toString(d)); return this; }
  public StringBuffer insert(int at, Object o) { insertAt(at, String.valueOf(o)); return this; }
  public StringBuffer insert(int at, String s) { insertAt(at, s); return this; }
  public StringBuffer insert(int at, char[] c) { insertAt(at, new String(c)); return this; }
  public StringBuffer insert(int at, boolean b) { insertAt(at, b ? "true" : "false"); return this; }
  public StringBuffer insert(int at, char c) { insertAt(at, String.valueOf(c)); return this; }
  public StringBuffer insert(int at, int i) { insertAt(at, Integer.toString(i)); return this; }
  public StringBuffer insert(int at, long l) { insertAt(at, Long.toString(l)); return this; }
  public StringBuffer insert(int at, float f) { insertAt(at, Float.toString(f)); return this; }
  public StringBuffer insert(int at, double d) { insertAt(at, Double.toString(d)); return this; }
  public StringBuffer delete(int b, int e) { removeRange(b, e); return this; }
  public StringBuffer deleteCharAt(int i) {
    if (i < 0 || i >= count) throw new StringIndexOutOfBoundsException(i);
    removeRange(i, i + 1);
    return this;
  }
  public StringBuffer reverse() { reverseChars(); return this; }
}
