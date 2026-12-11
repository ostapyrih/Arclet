package java.lang;

public final class System {
  public static final java.io.PrintStream out = new java.io.PrintStream(new Console(1));
  public static final java.io.PrintStream err = new java.io.PrintStream(new Console(2));
  private System() {}
  public static native long currentTimeMillis();
  public static native void arraycopy(Object src, int sp, Object dst, int dp, int n);
  public static native int identityHashCode(Object o);
  public static native String getProperty(String key);
  public static void exit(int code) { Runtime.getRuntime().exit(code); }
  public static void gc() { Runtime.getRuntime().gc(); }

  private static final class Console extends java.io.OutputStream {
    private final int fd;
    Console(int fd) { this.fd = fd; }
    public void write(int b) { write(fd, b); }
    private static native void write(int fd, int b);
  }
}
