package vmtest;

public class Threads {
  static int counter;
  static final Object lock = new Object();
  static boolean ready;

  static synchronized void bump() { counter++; }

  public static void main(String[] args) throws InterruptedException {
    Thread[] ts = new Thread[4];
    for (int i = 0; i < ts.length; i++) {
      ts[i] = new Thread(new Runnable() {
        public void run() {
          for (int k = 0; k < 5000; k++) bump();
        }
      });
      ts[i].start();
    }
    for (int i = 0; i < ts.length; i++) ts[i].join();
    System.out.println("counter " + counter);

    Thread waiter = new Thread() {
      public void run() {
        synchronized (lock) {
          while (!ready) {
            try {
              lock.wait();
            } catch (InterruptedException e) {
            }
          }
          System.out.println("woke up");
        }
      }
    };
    waiter.start();
    Thread.sleep(30);
    synchronized (lock) {
      ready = true;
      lock.notifyAll();
    }
    waiter.join();
    for (int i = 0; i < 48; i++) {
      Thread t = new Thread();
      t.start();
      t.join();
    }
    long t0 = System.currentTimeMillis();
    Thread.sleep(50);
    long dt = System.currentTimeMillis() - t0;
    System.out.println("slept " + (dt >= 45 && dt < 1000));
  }
}
