package java.lang;

public class Throwable {
  private String message;  // the VM sets this field for the exceptions it throws itself
  public Throwable() {}
  public Throwable(String m) { message = m; }
  public String getMessage() { return message; }
  public String toString() {
    String n = getClass().getName();
    return message != null ? n + ": " + message : n;
  }
  public void printStackTrace() { System.err.println(this); }
}
