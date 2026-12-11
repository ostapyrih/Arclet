package java.io;

public class ByteArrayInputStream extends InputStream {
  protected byte[] buf;
  protected int pos, mark, count;
  public ByteArrayInputStream(byte[] b) { this(b, 0, b.length); }
  public ByteArrayInputStream(byte[] b, int off, int n) {
    buf = b;
    pos = mark = off;
    count = Math.min(off + n, b.length);
  }
  public synchronized int read() { return pos < count ? buf[pos++] & 0xFF : -1; }
  public synchronized int read(byte[] b, int off, int n) {
    if (off < 0 || n < 0 || off > b.length - n) throw new IndexOutOfBoundsException();
    if (pos >= count) return -1;
    if (n > count - pos) n = count - pos;
    System.arraycopy(buf, pos, b, off, n);
    pos += n;
    return n;
  }
  public synchronized long skip(long n) {
    if (n > count - pos) n = count - pos;
    if (n < 0) return 0;
    pos += (int) n;
    return n;
  }
  public synchronized int available() { return count - pos; }
  public boolean markSupported() { return true; }
  public void mark(int limit) { mark = pos; }
  public synchronized void reset() { pos = mark; }
  public synchronized void close() {}
}
