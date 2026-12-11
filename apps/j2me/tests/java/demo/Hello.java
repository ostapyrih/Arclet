package demo;

// Test input for the J2ME class reader: constants of every kind, fields, a static
// initialiser, an interface, exceptions and a long method.
public class Hello implements Runnable {
  public static final int ANSWER = 42;
  static final long BIG = 1234567890123L;
  static final double PI = 3.14159;
  static final String NAME = "Arclet";
  private int count;
  protected float speed = 1.5f;
  static int[] table = new int[16];

  static {
    for (int i = 0; i < table.length; i++) table[i] = i * i;
  }

  public void run() {
    try {
      count += table[3];
    } catch (RuntimeException e) {
      count = -1;
    } finally {
      speed *= 2;
    }
  }

  public static int sum(int n) {
    int s = 0;
    for (int i = 0; i < n; i++) {
      switch (i % 4) {
        case 0: s += i; break;
        case 1: s -= 1; break;
        case 2: s ^= i; break;
        default: s += 7;
      }
    }
    return s;
  }

  public String toString() { return NAME + count; }
}
