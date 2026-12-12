package memory;

import javax.microedition.midlet.MIDlet;

public class MemoryProbe extends MIDlet {
  protected void startApp() {
    try {
      byte[] tooLarge = new byte[Integer.MAX_VALUE];
      throw new RuntimeException("unexpected allocation: " + tooLarge.length);
    } catch (OutOfMemoryError expected) {
      System.out.println("caught OOM");
    }
    byte[] pixels = new byte[512 * 1024];
    for (int i = 0; i < pixels.length; i += 4096) pixels[i] = (byte)(i >> 12);
    if (pixels[pixels.length - 4096] != 127) throw new RuntimeException("array data");
    System.out.println("512 KiB OK");
    notifyDestroyed();
  }
  protected void pauseApp() {}
  protected void destroyApp(boolean unconditional) {}
}
