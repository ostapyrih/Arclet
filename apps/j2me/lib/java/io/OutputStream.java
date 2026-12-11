package java.io;

public abstract class OutputStream {
  public abstract void write(int b) throws IOException;
  public void write(byte[] b) throws IOException { write(b, 0, b.length); }
  public void write(byte[] b, int off, int n) throws IOException {
    if (off < 0 || n < 0 || off > b.length - n) throw new IndexOutOfBoundsException();
    for (int i = 0; i < n; i++) write(b[off + i]);
  }
  public void flush() throws IOException {}
  public void close() throws IOException {}
}
