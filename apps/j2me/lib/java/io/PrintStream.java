package java.io;

public class PrintStream extends OutputStream {
  private OutputStream out;
  private boolean error;
  public PrintStream(OutputStream o) { out = o; }
  public void write(int b) {
    try {
      out.write(b);
    } catch (IOException e) {
      error = true;
    }
  }
  public void flush() {
    try {
      out.flush();
    } catch (IOException e) {
      error = true;
    }
  }
  public void close() {
    try {
      out.close();
    } catch (IOException e) {
      error = true;
    }
  }
  public boolean checkError() { return error; }
  public void print(String s) {
    if (s == null) s = "null";
    byte[] b = s.getBytes();
    try {
      out.write(b, 0, b.length);
    } catch (IOException e) {
      error = true;
    }
  }
  public void print(Object o) { print(String.valueOf(o)); }
  public void print(char[] c) { print(new String(c)); }
  public void print(boolean b) { print(b ? "true" : "false"); }
  public void print(char c) { print(String.valueOf(c)); }
  public void print(int i) { print(Integer.toString(i)); }
  public void print(long l) { print(Long.toString(l)); }
  public void print(float f) { print(Float.toString(f)); }
  public void print(double d) { print(Double.toString(d)); }
  public void println() { write('\n'); }
  public void println(String s) { print(s); println(); }
  public void println(Object o) { print(o); println(); }
  public void println(char[] c) { print(c); println(); }
  public void println(boolean b) { print(b); println(); }
  public void println(char c) { print(c); println(); }
  public void println(int i) { print(i); println(); }
  public void println(long l) { print(l); println(); }
  public void println(float f) { print(f); println(); }
  public void println(double d) { print(d); println(); }
}
