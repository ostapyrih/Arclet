package java.lang;

// Shared by StringBuffer (CLDC) and StringBuilder (what newer javac emits for "a" + b).
abstract class AbstractStringBuilder {
  char[] buf;
  int count;

  AbstractStringBuilder(int cap) { buf = new char[cap]; }

  void grow(int need) {
    if (need <= buf.length) return;
    int n = buf.length * 2 + 2;
    if (n < need) n = need;
    char[] b = new char[n];
    System.arraycopy(buf, 0, b, 0, count);
    buf = b;
  }
  void add(String s) {
    if (s == null) s = "null";
    int n = s.length();
    grow(count + n);
    s.getChars(0, n, buf, count);
    count += n;
  }
  void addChar(char c) {
    grow(count + 1);
    buf[count++] = c;
  }
  void insertAt(int at, String s) {
    if (at < 0 || at > count) throw new StringIndexOutOfBoundsException();
    if (s == null) s = "null";
    int n = s.length();
    grow(count + n);
    System.arraycopy(buf, at, buf, at + n, count - at);
    s.getChars(0, n, buf, at);
    count += n;
  }
  void removeRange(int b, int e) {
    if (e > count) e = count;
    if (b < 0 || b > e) throw new StringIndexOutOfBoundsException();
    System.arraycopy(buf, e, buf, b, count - e);
    count -= e - b;
  }
  public int length() { return count; }
  public int capacity() { return buf.length; }
  public char charAt(int i) {
    if (i < 0 || i >= count) throw new StringIndexOutOfBoundsException(i);
    return buf[i];
  }
  public void setCharAt(int i, char c) {
    if (i < 0 || i >= count) throw new StringIndexOutOfBoundsException(i);
    buf[i] = c;
  }
  public void setLength(int n) {
    if (n < 0) throw new StringIndexOutOfBoundsException(n);
    grow(n);
    for (int i = count; i < n; i++) buf[i] = 0;
    count = n;
  }
  public void ensureCapacity(int n) { grow(n); }
  public void getChars(int b, int e, char[] dst, int at) {
    if (b < 0 || e > count || b > e) throw new StringIndexOutOfBoundsException();
    System.arraycopy(buf, b, dst, at, e - b);
  }
  void reverseChars() {
    for (int i = 0, j = count - 1; i < j; i++, j--) {
      char t = buf[i];
      buf[i] = buf[j];
      buf[j] = t;
    }
  }
  public String toString() { return new String(buf, 0, count); }
}
