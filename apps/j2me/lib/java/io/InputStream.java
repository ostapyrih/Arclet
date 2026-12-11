package java.io;

public abstract class InputStream {
  public abstract int read() throws IOException;
  public int read(byte[] b) throws IOException { return read(b, 0, b.length); }
  public int read(byte[] b, int off, int n) throws IOException {
    if (off < 0 || n < 0 || off > b.length - n) throw new IndexOutOfBoundsException();
    int i = 0;
    for (; i < n; i++) {
      int c = read();
      if (c < 0) break;
      b[off + i] = (byte) c;
    }
    return i == 0 && n > 0 ? -1 : i;
  }
  public long skip(long n) throws IOException {
    long i = 0;
    while (i < n && read() >= 0) i++;
    return i;
  }
  public int available() throws IOException { return 0; }
  public void close() throws IOException {}
  public synchronized void mark(int limit) {}
  public synchronized void reset() throws IOException { throw new IOException("mark/reset not supported"); }
  public boolean markSupported() { return false; }
}
