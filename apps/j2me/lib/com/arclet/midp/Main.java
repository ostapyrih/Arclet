package com.arclet.midp;

import java.io.InputStream;
import java.util.Hashtable;
import java.util.Vector;
import javax.microedition.lcdui.Canvas;
import javax.microedition.lcdui.Command;
import javax.microedition.lcdui.Display;
import javax.microedition.lcdui.Displayable;
import javax.microedition.midlet.MIDlet;

// Starts the jar's MIDlet and is its event thread: buttons become key events, repaint
// requests become paint() calls, and HOME ends the MIDlet.
public final class Main {
  public static final Object lock = new Object();  // paint and key callbacks never overlap
  public static final Hashtable props = new Hashtable();
  private static final Vector serial = new Vector();
  private static MIDlet midlet;
  private static boolean exiting;
  private static int latched;  // game actions pressed since the last getKeyStates()

  // Button bit (ARC_BTN_*) -> MIDP key code: up down left right, A = fire, B = left soft key,
  // X Y = * #, L1 R1 = soft keys, START = left soft key, SELECT = right soft key.
  private static final int[] KEYS = {-1, -2, -3, -4, -5, -6, 42, 35, -6, -7, 0, 0, -6, -7, 0, 0};

  public static void main(String[] args) throws Exception {
    readManifest();
    String cls = (String) props.get("MIDlet-1");
    if (cls == null) throw new RuntimeException("no MIDlet-1 in the manifest");
    cls = cls.substring(cls.lastIndexOf(',') + 1).trim();
    midlet = (MIDlet) Class.forName(cls).newInstance();
    midlet.startAppPublic();
    loop();
  }

  private static void readManifest() throws java.io.IOException {
    InputStream in = Main.class.getResourceAsStream("/META-INF/MANIFEST.MF");
    if (in == null) return;
    byte[] b = new byte[in.available()];
    in.read(b);
    String text = new String(b);
    String key = null;
    StringBuffer val = new StringBuffer();
    int i = 0;
    while (i <= text.length()) {
      int e = text.indexOf('\n', i);
      if (e < 0) e = text.length();
      String line = text.substring(i, e);
      if (line.endsWith("\r")) line = line.substring(0, line.length() - 1);
      i = e + 1;
      if (line.startsWith(" ")) {
        val.append(line.substring(1));
        continue;
      }
      if (key != null) props.put(key, val.toString().trim());
      key = null;
      int c = line.indexOf(':');
      if (c > 0) {
        key = line.substring(0, c).trim();
        val.setLength(0);
        val.append(line.substring(c + 1));
      }
    }
    if (key != null) props.put(key, val.toString().trim());
  }

  private static void loop() throws InterruptedException {
    while (!exiting) {
      if (Host.shouldExit()) {
        try {
          midlet.destroyAppPublic();
        } catch (Throwable t) {
        }
        break;
      }
      for (int ev; (ev = Host.nextEvent()) != 0;) {
        int bit = ev & 0xFFFF;
        int code = bit < KEYS.length ? KEYS[bit] : 0;
        if (code == 0) continue;
        boolean down = (ev >> 16) == 1;
        if (down) latched |= 1 << Canvas.actionOf(code);
        synchronized (lock) {
          Displayable d = Display.current();
          if (d != null) {
            Command cmd = down && (code == -6 || code == -7) ? d.softCommand(code == -6) : null;
            if (cmd != null) d.fire(cmd);
            else d.key(code, down);
          }
        }
      }
      int pending;
      synchronized (serial) {
        pending = serial.size();
      }
      Display.servicePending();
      // A callback may queue itself again. Defer new work to the next pass
      // so painting, key events and HOME still get serviced.
      while (pending-- > 0) {
        Runnable r;
        synchronized (serial) {
          r = (Runnable) serial.elementAt(0);
          serial.removeElementAt(0);
        }
        r.run();
        Display.servicePending();
      }
      Thread.sleep(15);
    }
    System.exit(0);
  }

  public static void callSerially(Runnable r) {
    synchronized (serial) {
      serial.addElement(r);
    }
  }
  public static void exit() { exiting = true; }

  // GameCanvas.getKeyStates(): held now, plus pressed since the last call.
  public static int keyStates() {
    int held = Host.buttons(), s = latched;
    latched = 0;
    for (int bit = 0; bit < KEYS.length; bit++)
      if ((held & (1 << bit)) != 0 && KEYS[bit] != 0) s |= 1 << Canvas.actionOf(KEYS[bit]);
    return s & ~1;  // action 0 is "none"
  }
}
