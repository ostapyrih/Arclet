package javax.microedition.lcdui;

public class Ticker {
  private String text;
  public Ticker(String s) { text = s; }
  public String getString() { return text; }
  public void setString(String s) { text = s; }
}
