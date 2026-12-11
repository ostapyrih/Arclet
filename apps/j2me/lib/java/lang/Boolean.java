package java.lang;

public final class Boolean {
  public static final Boolean TRUE = new Boolean(true), FALSE = new Boolean(false);
  private final boolean value;
  public Boolean(boolean v) { value = v; }
  public static Boolean valueOf(boolean v) { return v ? TRUE : FALSE; }
  public boolean booleanValue() { return value; }
  public boolean equals(Object o) { return o instanceof Boolean && ((Boolean) o).value == value; }
  public int hashCode() { return value ? 1231 : 1237; }
  public String toString() { return value ? "true" : "false"; }
}
