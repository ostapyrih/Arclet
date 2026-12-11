package java.util;

// One thread per timer runs its tasks in time order.
public class Timer {
  private final Vector tasks = new Vector();
  private boolean cancelled;
  private final Thread thread;

  public Timer() {
    thread = new Thread() {
      public void run() { loop(); }
    };
    thread.start();
  }

  private void loop() {
    for (;;) {
      TimerTask due = null;
      synchronized (tasks) {
        while (!cancelled) {
          long now = System.currentTimeMillis();
          TimerTask first = null;
          for (int i = tasks.size() - 1; i >= 0; i--) {
            TimerTask t = (TimerTask) tasks.elementAt(i);
            if (t.cancelled) {
              tasks.removeElementAt(i);
            } else if (first == null || t.next < first.next) {
              first = t;
            }
          }
          if (first != null && first.next <= now) {
            due = first;
            due.last = due.next;
            if (due.period == 0) {
              tasks.removeElement(due);
              due.cancelled = true;
            } else {
              due.next = due.fixedRate ? due.next + due.period : now + due.period;
            }
            break;
          }
          try {
            tasks.wait(first == null ? 0 : first.next - now);
          } catch (InterruptedException e) {
          }
        }
        if (cancelled) return;
      }
      try {
        due.run();
      } catch (RuntimeException e) {
        System.err.println("TimerTask: " + e);
      }
    }
  }

  private void add(TimerTask t, long delay, long period, boolean fixed) {
    if (delay < 0 || period < 0) throw new IllegalArgumentException();
    synchronized (tasks) {
      if (cancelled || t.scheduled) throw new IllegalStateException();
      t.scheduled = true;
      t.next = System.currentTimeMillis() + delay;
      t.period = period;
      t.fixedRate = fixed;
      tasks.addElement(t);
      tasks.notify();
    }
  }
  public void schedule(TimerTask t, long delay) { add(t, delay, 0, false); }
  public void schedule(TimerTask t, Date when) { add(t, Math.max(0, when.getTime() - System.currentTimeMillis()), 0, false); }
  public void schedule(TimerTask t, long delay, long period) {
    if (period <= 0) throw new IllegalArgumentException();
    add(t, delay, period, false);
  }
  public void schedule(TimerTask t, Date first, long period) {
    if (period <= 0) throw new IllegalArgumentException();
    add(t, Math.max(0, first.getTime() - System.currentTimeMillis()), period, false);
  }
  public void scheduleAtFixedRate(TimerTask t, long delay, long period) {
    if (period <= 0) throw new IllegalArgumentException();
    add(t, delay, period, true);
  }
  public void scheduleAtFixedRate(TimerTask t, Date first, long period) {
    if (period <= 0) throw new IllegalArgumentException();
    add(t, Math.max(0, first.getTime() - System.currentTimeMillis()), period, true);
  }
  public void cancel() {
    synchronized (tasks) {
      cancelled = true;
      tasks.removeAllElements();
      tasks.notify();
    }
  }
}
