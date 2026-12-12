package com.arclet.midp;

// The console side of MIDP (midp/natives.cpp).
public final class Host {
  private Host() {}
  public static native int width();
  public static native int height();
  public static native boolean isColor();
  // Next button change: 0 = none, else (1 = pressed, 2 = released) << 16 | button bit index.
  public static native int nextEvent();
  public static native int buttons();  // held now, ARC_BTN_* bits
  public static native boolean shouldExit();
  public static native void present(byte[] pixels, int w, int h);
  public static native void vibrate(int ms);
  public static native int rmsCapacity();
  public static native int rmsLoad(byte[] data);
  public static native int rmsStore(byte[] data);
}
