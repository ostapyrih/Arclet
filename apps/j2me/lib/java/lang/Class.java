package java.lang;

public final class Class {
  private int id;  // the VM's class number
  private Class() {}
  public native String getName();
  public native boolean isInstance(Object o);
  public native boolean isArray();
  public native boolean isInterface();
  public native boolean isAssignableFrom(Class c);
  public static native Class forName(String name) throws ClassNotFoundException;
  public native Object newInstance() throws InstantiationException, IllegalAccessException;
  // A file of the game's jar: "/a.png" from the root, "a.png" next to this class.
  public java.io.InputStream getResourceAsStream(String name) {
    if (name.length() > 0 && name.charAt(0) == '/') {
      name = name.substring(1);
    } else {
      String n = getName();
      int dot = n.lastIndexOf('.');
      if (dot >= 0) name = n.substring(0, dot).replace('.', '/') + "/" + name;
    }
    int[] size = new int[1];
    int id = findResource(name, size);
    return id == 0 ? null : new ResourceStream(id, size[0]);
  }
  private static native int findResource(String path, int[] size);
  private static native int resourceRead(int id, int pos, byte[] dest, int offset, int length);

  // Stream the original JAR bytes directly from the mapped image. Opening a
  // level pack shouldn't require an array as large as the entire pack.
  private static final class ResourceStream extends java.io.InputStream {
    private final int id, size;
    private int pos, mark;
    ResourceStream(int id, int size) { this.id = id; this.size = size; }
    public synchronized int read() {
      return pos >= size ? -1 : resourceRead(id, pos++, null, 0, 1);
    }
    public synchronized int read(byte[] dest, int offset, int length) {
      if (offset < 0 || length < 0 || offset > dest.length - length) throw new IndexOutOfBoundsException();
      if (length == 0) return 0;
      if (pos == size) return -1;
      int n = resourceRead(id, pos, dest, offset, Math.min(length, size - pos));
      if (n > 0) pos += n;
      return n;
    }
    public synchronized long skip(long n) {
      int step = (int)Math.max(0L, Math.min(n, (long)(size - pos)));
      pos += step;
      return step;
    }
    public synchronized int available() { return size - pos; }
    public synchronized void mark(int limit) { mark = pos; }
    public synchronized void reset() { pos = mark; }
    public boolean markSupported() { return true; }
  }
  public String toString() { return (isInterface() ? "interface " : "class ") + getName(); }
}
