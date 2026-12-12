package javax.microedition.lcdui;

// Only so games that mention it link; it is not shown yet.
public class Alert extends Screen {
  public static final int FOREVER = -2;
  public Alert(String title) { setTitle(title); }
  public Alert(String title, String text, Image image, AlertType type) { setTitle(title); }
  public void setTimeout(int ms) {}
  public int getDefaultTimeout() { return 2000; }
  public void setString(String s) {}
  public void setImage(Image i) {}
  public void setType(AlertType t) {}
  void servicePending() {}
}
