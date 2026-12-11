package java.io;

public class ByteArrayOutputStream extends OutputStream {
  protected byte[] buf;
  protected int count;
  public ByteArrayOutputStream() { this(32); }
  public ByteArrayOutputStream(int size) {
    if (size < 0) throw new IllegalArgumentException();
    buf = new byte[size];
  }
  private void grow(int need) {
    if (need > buf.length) {
      byte[] b = new byte[Math.max(buf.length * 2, need)];
      System.arraycopy(buf, 0, b, 0, count);
      buf = b;
    }
  }
  public synchronized void write(int b) {
    grow(count + 1);
    buf[count++] = (byte) b;
  }
  public synchronized void write(byte[] b, int off, int n) {
    if (off < 0 || n < 0 || off > b.length - n) throw new IndexOutOfBoundsException();
    grow(count + n);
    System.arraycopy(b, off, buf, count, n);
    count += n;
  }
  public synchronized void reset() { count = 0; }
  public synchronized byte[] toByteArray() {
    byte[] b = new byte[count];
    System.arraycopy(buf, 0, b, 0, count);
    return b;
  }
  public int size() { return count; }
  public String toString() { return new String(buf, 0, count); }
  public synchronized void close() {}
}
