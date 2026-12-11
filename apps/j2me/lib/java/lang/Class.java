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
  public java.io.InputStream getResourceAsStream(String name) { return null; }
  public String toString() { return (isInterface() ? "interface " : "class ") + getName(); }
}
