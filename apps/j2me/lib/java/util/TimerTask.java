package java.util;

public abstract class TimerTask implements Runnable {
  long next;    // when it runs next, ms
  long period;  // 0 = once
  boolean fixedRate, cancelled, scheduled;
  long last;
  protected TimerTask() {}
  public abstract void run();
  public boolean cancel() {
    boolean was = scheduled && !cancelled;
    cancelled = true;
    return was;
  }
  public long scheduledExecutionTime() { return last; }
}
