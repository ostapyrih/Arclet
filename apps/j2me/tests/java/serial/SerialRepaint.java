package serial;

import javax.microedition.lcdui.Canvas;
import javax.microedition.lcdui.Display;
import javax.microedition.lcdui.Graphics;
import javax.microedition.midlet.MIDlet;

public class SerialRepaint extends MIDlet implements Runnable {
  private Display display;
  private Canvas canvas;

  protected void startApp() {
    display = Display.getDisplay(this);
    canvas = new Canvas() {
      protected void paint(Graphics g) {
        g.fillRect(0, 0, getWidth(), getHeight());
      }
      protected void keyPressed(int key) {
        System.out.println("key delivered");
      }
    };
    display.setCurrent(canvas);
    display.callSerially(this);
  }

  public void run() {
    canvas.repaint();
    display.callSerially(this);
  }

  protected void pauseApp() {}
  protected void destroyApp(boolean unconditional) {}
}
