package rms;

import javax.microedition.midlet.MIDlet;
import javax.microedition.rms.RecordEnumeration;
import javax.microedition.rms.RecordStore;
import javax.microedition.rms.RecordStoreException;
import javax.microedition.rms.RecordStoreFullException;

public class RmsTest extends MIDlet {
  protected void startApp() {
    try {
      runTest();
    } catch (RecordStoreException error) {
      throw new RuntimeException(error.toString());
    }
    notifyDestroyed();
  }

  private void runTest() throws RecordStoreException {
    if (RecordStore.listRecordStores() == null) {
      RecordStore store = RecordStore.openRecordStore("test", true);
      check(store.addRecord(new byte[] {3, 4}, 0, 2) == 1);
      check(store.addRecord(new byte[] {7}, 0, 1) == 2);
      store.setRecord(1, new byte[] {5, 6, 7}, 1, 2);
      try {
        store.addRecord(new byte[4096], 0, 4096);
        throw new RuntimeException("RMS accepted oversized data");
      } catch (RecordStoreFullException expected) {}
      check(store.getNumRecords() == 2);
      store.closeRecordStore();
      System.out.println("RMS wrote records");
    } else {
      check(RecordStore.listRecordStores()[0].equals("test"));
      RecordStore store = RecordStore.openRecordStore("test", false);
      RecordEnumeration records = store.enumerateRecords(null, null, false);
      check(records.numRecords() == 2 && records.nextRecordId() == 1);
      records.reset();
      byte[] first = records.nextRecord();
      check(first.length == 2 && first[0] == 6 && first[1] == 7);
      byte[] buffer = {1, 0, 0, 2};
      check(store.getRecord(1, buffer, 1) == 2);
      check(buffer[0] == 1 && buffer[1] == 6 && buffer[2] == 7 && buffer[3] == 2);
      try {
        store.getRecord(1, buffer, 3);
        throw new RuntimeException("RMS accepted an undersized buffer");
      } catch (ArrayIndexOutOfBoundsException expected) {}
      check(records.nextRecord()[0] == 7 && !records.hasNextElement());
      records.destroy();
      check(store.addRecord(null, 0, 0) == 3);
      check(store.getRecord(3, buffer, buffer.length) == 0);
      store.closeRecordStore();
      RecordStore.deleteRecordStore("test");
      check(RecordStore.listRecordStores() == null);
      System.out.println("RMS read records");
    }
  }

  private static void check(boolean ok) {
    if (!ok) throw new RuntimeException("RMS assertion failed");
  }

  protected void pauseApp() {}
  protected void destroyApp(boolean unconditional) {}
}
