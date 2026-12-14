package javax.microedition.media;

import java.io.IOException;
import java.io.InputStream;

public final class Manager {
  private Manager() {}

  public static Player createPlayer(InputStream stream, String type) throws IOException, MediaException {
    if (stream == null) throw new IllegalArgumentException();
    // Report unavailable playback through MMAPI's normal fallback path.
    throw new MediaException("Audio playback is unavailable");
  }
}
