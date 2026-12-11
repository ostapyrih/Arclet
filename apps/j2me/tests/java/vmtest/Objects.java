package vmtest;

import java.util.Enumeration;
import java.util.Hashtable;
import java.util.Random;
import java.util.Stack;
import java.util.Vector;

public class Objects {
  interface Shape {
    int area();
    String name();
  }
  static abstract class Base implements Shape {
    static int made;
    protected int id;
    Base() { id = ++made; }
    public String name() { return "shape" + id; }
    public String toString() { return name() + "=" + area(); }
  }
  static class Rect extends Base {
    int w, h;
    Rect(int w, int h) { this.w = w; this.h = h; }
    public int area() { return w * h; }
  }
  static final class Square extends Rect {
    Square(int s) { super(s, s); }
    public String name() { return "square" + id; }
  }
  static class Circle extends Base {
    final int r;
    Circle(int r) { this.r = r; }
    public int area() { return 3 * r * r; }
  }
  static class Counter {
    static int[] squares;
    static String label = "counter";
    static {
      squares = new int[10];
      for (int i = 0; i < 10; i++) squares[i] = i * i;
    }
  }

  public static void main(String[] args) {
    Shape[] shapes = {new Rect(2, 3), new Square(4), new Circle(5), new Rect(1, 1)};
    int total = 0;
    for (int i = 0; i < shapes.length; i++) {
      total += shapes[i].area();
      System.out.println(shapes[i] + " " + (shapes[i] instanceof Rect) + " " + (shapes[i] instanceof Square) + " " +
                         shapes[i].getClass().getName());
    }
    System.out.println("total " + total + " made " + Base.made);
    System.out.println(Counter.label + " " + Counter.squares[7]);

    int[][] grid = new int[4][5];
    for (int y = 0; y < 4; y++)
      for (int x = 0; x < 5; x++) grid[y][x] = x * y;
    long[] ls = new long[3];
    ls[1] = 1L << 40;
    char[] cs = "hello".toCharArray();
    cs[0] = 'J';
    boolean[] bs = new boolean[2];
    bs[1] = true;
    String[][] names = new String[2][];
    names[1] = new String[] {"a", "b"};
    System.out.println(grid[3][4] + " " + grid.length + " " + grid[0].length + " " + ls[1] + " " + new String(cs) + " " + bs[1] +
                       " " + names[1][1] + " " + (names[0] == null));
    int[] copy = (int[]) grid[2].clone();
    copy[0] = 99;
    System.out.println(copy[0] + " " + grid[2][0] + " " + copy.length);

    String s = "Arclet console";
    System.out.println(s.length() + " " + s.charAt(3) + " " + s.indexOf('c') + " " + s.indexOf("con") + " " + s.lastIndexOf('o') +
                       " " + s.substring(7) + " " + s.toUpperCase() + " " + s.replace('o', '0') + " " + s.startsWith("Arc") +
                       " " + s.endsWith("le") + " " + s.equals("Arclet console") + " " + s.hashCode() + " " +
                       "  pad ".trim() + "|" + s.compareTo("Arcade") + " " + "Кирилиця".length() + " " + "ÄÖ".toLowerCase());
    StringBuffer sb = new StringBuffer("abc");
    sb.insert(1, 42).append(true).append('z').append(1.5).reverse();
    sb.setCharAt(0, 'Q');
    sb.deleteCharAt(1);
    System.out.println(sb + " " + sb.length());
    byte[] utf = "Привіт".getBytes();
    System.out.println(utf.length + " " + new String(utf) + " " + String.valueOf(new char[] {'o', 'k'}));

    Vector v = new Vector();
    for (int i = 0; i < 25; i++) v.addElement(new Integer(i * 3));
    v.removeElementAt(0);
    v.insertElementAt("first", 0);
    v.removeElement(new Integer(9));
    System.out.println(v.size() + " " + v.elementAt(0) + " " + v.lastElement() + " " + v.indexOf(new Integer(30)) + " " + v.contains("first"));
    Hashtable h = new Hashtable();
    for (int i = 0; i < 50; i++) h.put("k" + i, new Integer(i));
    h.remove("k7");
    int ks = 0;
    for (Enumeration e = h.keys(); e.hasMoreElements();) ks += ((String) e.nextElement()).length();
    System.out.println(h.size() + " " + h.get("k42") + " " + h.get("k7") + " " + h.containsKey("k3") + " " + ks);
    Stack st = new Stack();
    st.push("a");
    st.push("b");
    System.out.println(st.pop() + " " + st.peek() + " " + st.empty());
    Random r = new Random(12345);
    System.out.println(r.nextInt() + " " + r.nextInt(100) + " " + r.nextLong() + " " + r.nextBoolean() + " " + r.nextInt(64));
    Object o = new Integer(5);
    System.out.println(o.equals(new Integer(5)) + " " + new Long(77).hashCode() + " " + Boolean.TRUE + " " + new Character('x'));
  }
}
