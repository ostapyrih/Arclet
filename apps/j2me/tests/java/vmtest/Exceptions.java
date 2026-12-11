package vmtest;

public class Exceptions {
  static class MyException extends Exception {
    int code;
    MyException(String m, int c) { super(m); code = c; }
  }
  static int depth;
  static int recurse(int n) { depth++; return n <= 0 ? 0 : 1 + recurse(n - 1); }
  static void thrower(int k) throws MyException {
    if (k > 2) throw new MyException("too big", k);
  }
  static String fin() {
    StringBuffer b = new StringBuffer();
    for (int i = 0; i < 3; i++) {
      try {
        b.append('t').append(i);
        if (i == 1) continue;
        if (i == 2) return b.append("r").toString();
      } finally {
        b.append('f');
      }
    }
    return "never";
  }
  static String name(Throwable t) { return t.getClass().getName(); }

  public static void main(String[] args) {
    try {
      int[] a = new int[2];
      a[5] = 1;
    } catch (ArrayIndexOutOfBoundsException e) {
      System.out.println("caught " + name(e));
    }
    try {
      Object o = null;
      o.hashCode();
    } catch (NullPointerException e) {
      System.out.println("caught " + name(e));
    }
    try {
      int z = 0;
      System.out.println(5 / z);
    } catch (ArithmeticException e) {
      System.out.println("caught " + name(e) + " " + e.getMessage());
    }
    try {
      Object s = "str";
      Integer i = (Integer) s;
      System.out.println(i);
    } catch (ClassCastException e) {
      System.out.println("caught " + name(e));
    }
    try {
      int[] neg = new int[-1];
      System.out.println(neg.length);
    } catch (NegativeArraySizeException e) {
      System.out.println("caught " + name(e));
    }
    try {
      Object[] arr = new String[1];
      arr[0] = new Integer(1);
    } catch (ArrayStoreException e) {
      System.out.println("caught " + name(e));
    }
    for (int k = 0; k < 5; k++) {
      try {
        thrower(k);
        System.out.println("ok " + k);
      } catch (MyException e) {
        System.out.println("my " + e.getMessage() + " " + e.code);
      } finally {
        System.out.println("finally " + k);
      }
    }
    System.out.println(fin());
    try {
      try {
        throw new IllegalStateException("inner");
      } finally {
        System.out.println("inner finally");
      }
    } catch (RuntimeException e) {
      System.out.println("outer " + e.getMessage() + " " + name(e));
    }
    try {
      Integer.parseInt("12x");
    } catch (NumberFormatException e) {
      System.out.println("caught " + name(e));
    }
    try {
      "abc".substring(5);
    } catch (IndexOutOfBoundsException e) {
      System.out.println("caught " + name(e));
    }
    System.out.println(recurse(500) + " " + depth);
    try {
      Class c = Class.forName("vmtest.Exceptions$MyException");
      System.out.println(c.getName() + " " + c.isInstance(new MyException("x", 1)));
      Class.forName("no.Such");
    } catch (ClassNotFoundException e) {
      System.out.println("caught " + name(e));
    }
    synchronized (Exceptions.class) {
      System.out.println("in monitor");
    }
  }
}
