package com.nokia.mid.ui;

import javax.microedition.lcdui.Image;

public interface DirectGraphics {
  int FLIP_HORIZONTAL = 8192, FLIP_VERTICAL = 16384;
  int ROTATE_90 = 90, ROTATE_180 = 180, ROTATE_270 = 270;

  void drawImage(Image image, int x, int y, int anchor, int manipulation);
}
