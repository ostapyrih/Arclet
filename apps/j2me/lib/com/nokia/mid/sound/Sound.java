package com.nokia.mid.sound;

// The MIDP host does not yet play Nokia's proprietary sound format.
public class Sound {
  public Sound(int frequency, long duration) {}
  public Sound(byte[] data, int type) {}
  public void play(int loops) {}
}
