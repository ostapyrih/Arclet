package vmtest;

public class Arith {
  static int[] ints = {0, 1, -1, 7, -7, 2147483647, -2147483648, 1000000007, 65535, -65536};
  static long[] longs = {0L, 1L, -1L, 9223372036854775807L, -9223372036854775808L, 123456789012345L, -42L};
  static double[] doubles = {0.0, -0.0, 1.0, -1.5, 0.1, 1e-3, 9.999e-4, 1e7, 12345678.9, 3.14159265358979, 1e300, 4.9e-324,
                             Double.NaN, Double.POSITIVE_INFINITY, Double.NEGATIVE_INFINITY, 2.5e9, -1e-10, 100.0};
  static float[] floats = {0.0f, 1.0f, -2.5f, 0.1f, 3.4028235e38f, 1.4e-45f, 1e7f, 1.2345e-5f, Float.NaN, 33.333f};

  public static void main(String[] args) {
    for (int i = 0; i < ints.length; i++) {
      for (int j = 0; j < ints.length; j++) {
        int a = ints[i], b = ints[j];
        StringBuffer s = new StringBuffer();
        s.append(a + b).append(' ').append(a - b).append(' ').append(a * b).append(' ');
        if (b != 0) s.append(a / b).append(' ').append(a % b).append(' ');
        s.append(a << (b & 63)).append(' ').append(a >> b).append(' ').append(a >>> b).append(' ');
        s.append(a & b).append(' ').append(a | b).append(' ').append(a ^ b);
        s.append(a < b).append(a == b);
        System.out.println(s.toString());
      }
    }
    for (int i = 0; i < longs.length; i++) {
      for (int j = 0; j < longs.length; j++) {
        long a = longs[i], b = longs[j];
        System.out.println(a + b + " " + (a - b) + " " + a * b + " " + (b != 0 ? a / b + " " + a % b : "-") + " " +
                           (a << (int) (b & 70)) + " " + (a >> (int) b) + " " + (a >>> (int) b) + " " + (a & b) + " " +
                           (a | b) + " " + (a ^ b) + " " + (a < b) + " " + (int) a + " " + (short) a + " " + (byte) a + " " +
                           (char) a % 1000);
      }
    }
    for (int i = 0; i < doubles.length; i++) {
      double d = doubles[i];
      System.out.println(d + " " + (float) d + " " + (int) d + " " + (long) d + " " + (d * 3) + " " + (d / 7) + " " + (d % 2.5) +
                         " " + (d < 1) + " " + (d > 1) + " " + (d == d) + " " + Math.sqrt(Math.abs(d)) + " " + Math.floor(d) +
                         " " + Math.ceil(d) + " " + -d);
    }
    for (int i = 0; i < floats.length; i++) {
      float f = floats[i];
      System.out.println(f + " " + (double) f + " " + (int) f + " " + (long) f + " " + (f * 3) + " " + (f / 7) + " " + (f % 2.5f) +
                         " " + Float.floatToIntBits(f) + " " + Math.max(f, 1f) + " " + Math.min(f, -1f));
    }
    System.out.println(Integer.toString(255, 16) + " " + Integer.toHexString(-1) + " " + Integer.toBinaryString(10) + " " +
                       Integer.parseInt("-123") + " " + Long.parseLong("9223372036854775807") + " " + Integer.parseInt("7fffffff", 16));
    System.out.println(Double.parseDouble("1.5e3") + " " + Float.parseFloat("2.25") + " " + Double.parseDouble(" -0.125 "));
    System.out.println(Math.round(2.5) + " " + Math.round(-2.5) + " " + Math.round(2.4f) + " " + Math.abs(-7) + " " + Math.pow(2, 10));
    char c = 'A';
    c += 2;
    short sh = (short) 40000;
    byte by = (byte) 200;
    System.out.println(c + " " + (int) c + " " + sh + " " + by + " " + (char) (c + 1));
    int sum = 0;
    for (int i = 0; i < 100; i++) {
      switch (i % 7) {
        case 0: sum += i; break;
        case 1: sum -= 3; break;
        case 2: case 3: sum ^= i; break;
        case 6: sum *= 2; break;
        default: sum++;
      }
      switch (i * 1000) {
        case 5000: sum += 11; break;
        case 70000: sum -= 13; break;
        case -1: sum = 0; break;
      }
    }
    System.out.println("sum " + sum);
  }
}
