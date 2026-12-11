package java.io;

public class DataInputStream extends InputStream implements DataInput {
  protected InputStream in;
  public DataInputStream(InputStream in) { this.in = in; }
  public int read() throws IOException { return in.read(); }
  public int read(byte[] b, int off, int n) throws IOException { return in.read(b, off, n); }
  public long skip(long n) throws IOException { return in.skip(n); }
  public int available() throws IOException { return in.available(); }
  public void close() throws IOException { in.close(); }
  public synchronized void mark(int limit) { in.mark(limit); }
  public synchronized void reset() throws IOException { in.reset(); }
  public boolean markSupported() { return in.markSupported(); }
  public final void readFully(byte[] b) throws IOException { readFully(b, 0, b.length); }
  public final void readFully(byte[] b, int off, int n) throws IOException {
    while (n > 0) {
      int k = in.read(b, off, n);
      if (k < 0) throw new EOFException();
      off += k;
      n -= k;
    }
  }
  public final int skipBytes(int n) throws IOException {
    int i = 0;
    while (i < n && in.read() >= 0) i++;
    return i;
  }
  private int next() throws IOException {
    int c = in.read();
    if (c < 0) throw new EOFException();
    return c;
  }
  public final boolean readBoolean() throws IOException { return next() != 0; }
  public final byte readByte() throws IOException { return (byte) next(); }
  public final int readUnsignedByte() throws IOException { return next(); }
  public final short readShort() throws IOException { return (short) readUnsignedShort(); }
  public final int readUnsignedShort() throws IOException {
    int a = next();
    return (a << 8) | next();
  }
  public final char readChar() throws IOException { return (char) readUnsignedShort(); }
  public final int readInt() throws IOException {
    int a = next(), b = next(), c = next();
    return (a << 24) | (b << 16) | (c << 8) | next();
  }
  public final long readLong() throws IOException {
    long hi = readInt();
    return (hi << 32) | (readInt() & 0xFFFFFFFFL);
  }
  public final float readFloat() throws IOException { return Float.intBitsToFloat(readInt()); }
  public final double readDouble() throws IOException { return Double.longBitsToDouble(readLong()); }
  public final String readUTF() throws IOException { return readUTF(this); }
  public static final String readUTF(DataInput in) throws IOException {
    int n = in.readUnsignedShort();
    byte[] b = new byte[n];
    in.readFully(b);
    char[] out = new char[n];
    int k = 0;
    for (int i = 0; i < n;) {
      int c = b[i++] & 0xFF;
      if (c < 0x80) {
        out[k++] = (char) c;
      } else if ((c & 0xE0) == 0xC0) {
        if (i >= n) throw new UTFDataFormatException();
        out[k++] = (char) (((c & 0x1F) << 6) | (b[i++] & 0x3F));
      } else if ((c & 0xF0) == 0xE0) {
        if (i + 1 >= n) throw new UTFDataFormatException();
        out[k++] = (char) (((c & 0x0F) << 12) | ((b[i] & 0x3F) << 6) | (b[i + 1] & 0x3F));
        i += 2;
      } else {
        throw new UTFDataFormatException();
      }
    }
    return new String(out, 0, k);
  }
}
