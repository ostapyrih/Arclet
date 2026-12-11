package vmtest;

import java.util.Vector;

// Allocates far more than the heap holds: only works if garbage is collected.
public class Gc {
  static class Node {
    Node next;
    int[] payload;
    Node(Node n, int size) { next = n; payload = new int[size]; }
  }

  public static void main(String[] args) {
    long sum = 0;
    for (int round = 0; round < 200; round++) {
      Node head = null;
      for (int i = 0; i < 100; i++) head = new Node(head, 20 + (i % 13));
      for (Node n = head; n != null; n = n.next) sum += n.payload.length;
      String s = "";
      for (int i = 0; i < 20; i++) s = s + i;
      sum += s.length();
    }
    Vector keep = new Vector();
    for (int i = 0; i < 100; i++) keep.addElement(new byte[100]);
    System.gc();
    System.out.println("sum " + sum + " kept " + keep.size());
  }
}
