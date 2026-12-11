package rockrain;

import java.io.IOException;
import java.util.Random;
import javax.microedition.lcdui.Font;
import javax.microedition.lcdui.Graphics;
import javax.microedition.lcdui.Image;
import javax.microedition.lcdui.game.GameCanvas;

public class Game extends GameCanvas implements Runnable {
  private static final int TITLE = 0, PLAY = 1, OVER = 2;
  private static final int MAX_ROCKS = 12;
  private final RockRain midlet;
  private final Random random = new Random();
  private final int w, h;
  private final Image ship;
  private final Font small = Font.getFont(Font.FACE_SYSTEM, Font.STYLE_PLAIN, Font.SIZE_SMALL);
  private final Font big = Font.getFont(Font.FACE_SYSTEM, Font.STYLE_BOLD, Font.SIZE_MEDIUM);
  private volatile boolean running = true;
  private int state = TITLE;
  private int x;                        // ship centre, in 1/16 pixels
  private final int[] rx = new int[MAX_ROCKS], ry = new int[MAX_ROCKS], rs = new int[MAX_ROCKS], rv = new int[MAX_ROCKS];
  private int score, best, frame, spawn;

  public Game(RockRain m) {
    super(true);
    midlet = m;
    w = getWidth();
    h = getHeight();
    Image img = null;
    try {
      img = Image.createImage("/ship.png");
    } catch (IOException e) {
      System.out.println("no ship image: " + e);
    }
    ship = img;
  }

  public void stop() { running = false; }

  private void reset() {
    x = (w / 2) << 4;
    for (int i = 0; i < MAX_ROCKS; i++) rs[i] = 0;
    score = 0;
    spawn = 0;
    frame = 0;
  }

  public void run() {
    Graphics g = getGraphics();
    while (running) {
      long start = System.currentTimeMillis();
      int keys = getKeyStates();
      update(keys);
      draw(g);
      flushGraphics();
      long dt = System.currentTimeMillis() - start;
      try {
        Thread.sleep(Math.max(5, 33 - dt));
      } catch (InterruptedException e) {
      }
    }
  }

  private void update(int keys) {
    frame++;
    if (state != PLAY) {
      if ((keys & FIRE_PRESSED) != 0 && frame > 10) {
        reset();
        state = PLAY;
      }
      return;
    }
    if ((keys & LEFT_PRESSED) != 0) x -= 40;
    if ((keys & RIGHT_PRESSED) != 0) x += 40;
    int half = ship != null ? ship.getWidth() / 2 : 4;
    x = Math.max(half << 4, Math.min((w - half) << 4, x));
    if (--spawn <= 0) {
      for (int i = 0; i < MAX_ROCKS; i++) {
        if (rs[i] == 0) {
          rs[i] = 2 + random.nextInt(3);
          rx[i] = random.nextInt(w);
          ry[i] = -rs[i] << 4;
          rv[i] = 6 + random.nextInt(6) + Math.min(score / 5, 20);
          break;
        }
      }
      spawn = Math.max(6, 26 - score / 4);
    }
    int sy = h - 6, sx = x >> 4;
    for (int i = 0; i < MAX_ROCKS; i++) {
      if (rs[i] == 0) continue;
      ry[i] += rv[i];
      int y = ry[i] >> 4;
      if (y - rs[i] > h) {
        rs[i] = 0;
        score++;
        continue;
      }
      int dx = rx[i] - sx, dy = y - sy;
      int r = rs[i] + 2;
      if (dx * dx + dy * dy < r * r) {
        state = OVER;
        frame = 0;
        if (score > best) best = score;
      }
    }
  }

  private void draw(Graphics g) {
    g.setColor(0x000000);
    g.fillRect(0, 0, w, h);
    g.setColor(0xFFFFFF);
    if (state == TITLE) {
      g.setFont(big);
      g.drawString("ROCK RAIN", w / 2, h / 2 - 12, Graphics.HCENTER | Graphics.BOTTOM);
      g.setFont(small);
      g.drawString("dodge the rocks", w / 2, h / 2 - 2, Graphics.HCENTER | Graphics.BOTTOM);
      if ((frame / 8) % 2 == 0) g.drawString("press A", w / 2, h / 2 + 10, Graphics.HCENTER | Graphics.TOP);
      drawShip(g, w / 2, h - 6);
      return;
    }
    for (int i = 0; i < MAX_ROCKS; i++) {
      if (rs[i] == 0) continue;
      int y = ry[i] >> 4, r = rs[i];
      g.setColor(0xC0C0C0);
      g.fillArc(rx[i] - r, y - r, r * 2, r * 2, 0, 360);
      g.setColor(0xFFFFFF);
      g.drawArc(rx[i] - r, y - r, r * 2, r * 2, 0, 360);
    }
    drawShip(g, x >> 4, h - 6);
    g.setColor(0xFFFFFF);
    g.setFont(small);
    g.drawString(String.valueOf(score), w - 2, 1, Graphics.RIGHT | Graphics.TOP);
    if (state == OVER) {
      g.setColor(0x000000);
      g.fillRect(w / 2 - 40, h / 2 - 16, 80, 30);
      g.setColor(0xFFFFFF);
      g.drawRect(w / 2 - 40, h / 2 - 16, 79, 29);
      g.setFont(big);
      g.drawString("GAME OVER", w / 2, h / 2 - 13, Graphics.HCENTER | Graphics.TOP);
      g.setFont(small);
      g.drawString("score " + score + "  best " + best, w / 2, h / 2 + 4, Graphics.HCENTER | Graphics.TOP);
    }
  }

  private void drawShip(Graphics g, int cx, int cy) {
    if (ship != null) {
      g.drawImage(ship, cx, cy, Graphics.HCENTER | Graphics.VCENTER);
    } else {
      g.fillTriangle(cx, cy - 4, cx - 4, cy + 3, cx + 4, cy + 3);
    }
  }
}
