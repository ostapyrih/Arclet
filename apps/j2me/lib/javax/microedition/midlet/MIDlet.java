package javax.microedition.midlet;

import com.arclet.midp.Main;

public abstract class MIDlet {
  protected MIDlet() {}
  protected abstract void startApp() throws MIDletStateChangeException;
  protected abstract void pauseApp();
  protected abstract void destroyApp(boolean unconditional) throws MIDletStateChangeException;
  public final void notifyDestroyed() { Main.exit(); }
  public final void notifyPaused() {}
  public final void resumeRequest() {}
  public final String getAppProperty(String key) { return (String) Main.props.get(key); }
  public final boolean platformRequest(String url) { return false; }
  public final int checkPermission(String p) { return 1; }
  // For Main, which is in another package.
  public final void startAppPublic() throws MIDletStateChangeException { startApp(); }
  public final void destroyAppPublic() throws MIDletStateChangeException { destroyApp(true); }
}
