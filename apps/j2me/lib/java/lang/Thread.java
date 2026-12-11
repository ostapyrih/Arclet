package java.lang;

public class Thread implements Runnable {
  public static final int MIN_PRIORITY = 1, NORM_PRIORITY = 5, MAX_PRIORITY = 10;
  private Runnable target;
  private String name;
  private int priority = NORM_PRIORITY;
  private int vmThread;  // the VM's thread number, 0 = not started
  private boolean alive;
  private static int counter;

  public Thread() { this(null, null); }
  public Thread(Runnable r) { this(r, null); }
  public Thread(String n) { this(null, n); }
  public Thread(Runnable r, String n) {
    target = r;
    name = n != null ? n : "Thread-" + (counter++);
  }
  public void run() {
    if (target != null) target.run();
  }
  public synchronized void start() {
    if (vmThread != 0) throw new IllegalThreadStateException();
    alive = true;
    start0();
  }
  private native void start0();
  // Called by the VM as the new thread's first frame.
  private void entry() {
    try {
      run();
    } catch (Throwable t) {
      System.err.println("Uncaught exception in " + name + ": " + t);
    }
    alive = false;
  }
  public final boolean isAlive() { return alive; }
  public final void setPriority(int p) { priority = p; }
  public final int getPriority() { return priority; }
  public final String getName() { return name; }
  public void interrupt() {}
  public static native Thread currentThread();
  public static native void yield();
  public static native void sleep(long ms) throws InterruptedException;
  public static int activeCount() { return 1; }
  public final void join() throws InterruptedException {
    while (alive) sleep(10);
  }
  public String toString() { return "Thread[" + name + "," + priority + "]"; }
}
