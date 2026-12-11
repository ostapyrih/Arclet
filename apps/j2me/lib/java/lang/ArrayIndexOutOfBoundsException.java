package java.lang;

public class ArrayIndexOutOfBoundsException extends IndexOutOfBoundsException {
  public ArrayIndexOutOfBoundsException() {}
  public ArrayIndexOutOfBoundsException(String m) { super(m); }
  public ArrayIndexOutOfBoundsException(int i) { super("Index out of range: " + i); }
}
