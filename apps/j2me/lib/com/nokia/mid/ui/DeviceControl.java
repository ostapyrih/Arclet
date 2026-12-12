package com.nokia.mid.ui;

public final class DeviceControl {
  private DeviceControl() {}

  // Arclet owns display brightness; games cannot override the player's setting.
  public static void setLights(int light, int level) {}
}
