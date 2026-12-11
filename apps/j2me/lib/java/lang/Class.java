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
    byte[] b = resource(name);
    return b == null ? null : new java.io.ByteArrayInputStream(b);
  }
  static native byte[] resource(String path);
  public String toString() { return (isInterface() ? "interface " : "class ") + getName(); }
}
