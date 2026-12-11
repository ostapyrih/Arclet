package java.util;

public class Hashtable {
  private static final class Entry {
    final int hash;
    final Object key;
    Object value;
    Entry next;
    Entry(int h, Object k, Object v, Entry n) { hash = h; key = k; value = v; next = n; }
  }
  private Entry[] table;
  private int count;

  public Hashtable() { this(11); }
  public Hashtable(int cap) {
    if (cap < 0) throw new IllegalArgumentException();
    table = new Entry[cap > 0 ? cap : 1];
  }
  public int size() { return count; }
  public boolean isEmpty() { return count == 0; }
  private int slot(int h, int n) { return (h & 0x7fffffff) % n; }
  public synchronized boolean contains(Object v) {
    if (v == null) throw new NullPointerException();
    for (int i = 0; i < table.length; i++)
      for (Entry e = table[i]; e != null; e = e.next)
        if (e.value.equals(v)) return true;
    return false;
  }
  public synchronized boolean containsKey(Object k) { return find(k) != null; }
  private Entry find(Object k) {
    int h = k.hashCode();
    for (Entry e = table[slot(h, table.length)]; e != null; e = e.next)
      if (e.hash == h && e.key.equals(k)) return e;
    return null;
  }
  public synchronized Object get(Object k) {
    Entry e = find(k);
    return e != null ? e.value : null;
  }
  protected void rehash() {
    Entry[] old = table;
    Entry[] t = new Entry[old.length * 2 + 1];
    for (int i = 0; i < old.length; i++) {
      for (Entry e = old[i]; e != null;) {
        Entry next = e.next;
        int s = slot(e.hash, t.length);
        e.next = t[s];
        t[s] = e;
        e = next;
      }
    }
    table = t;
  }
  public synchronized Object put(Object k, Object v) {
    if (v == null) throw new NullPointerException();
    Entry e = find(k);
    if (e != null) {
      Object old = e.value;
      e.value = v;
      return old;
    }
    if (count >= table.length * 3 / 4) rehash();
    int h = k.hashCode(), s = slot(h, table.length);
    table[s] = new Entry(h, k, v, table[s]);
    count++;
    return null;
  }
  public synchronized Object remove(Object k) {
    int h = k.hashCode(), s = slot(h, table.length);
    for (Entry e = table[s], prev = null; e != null; prev = e, e = e.next) {
      if (e.hash == h && e.key.equals(k)) {
        if (prev != null) prev.next = e.next;
        else table[s] = e.next;
        count--;
        return e.value;
      }
    }
    return null;
  }
  public synchronized void clear() {
    for (int i = 0; i < table.length; i++) table[i] = null;
    count = 0;
  }
  private Enumeration walk(final boolean keys) {
    final Vector v = new Vector(count);
    for (int i = 0; i < table.length; i++)
      for (Entry e = table[i]; e != null; e = e.next) v.addElement(keys ? e.key : e.value);
    return v.elements();
  }
  public synchronized Enumeration keys() { return walk(true); }
  public synchronized Enumeration elements() { return walk(false); }
  public synchronized String toString() {
    StringBuffer b = new StringBuffer("{");
    boolean first = true;
    for (int i = 0; i < table.length; i++)
      for (Entry e = table[i]; e != null; e = e.next) {
        if (!first) b.append(", ");
        first = false;
        b.append(e.key).append('=').append(e.value);
      }
    return b.append('}').toString();
  }
}
