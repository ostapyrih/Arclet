package javax.microedition.rms;

import com.arclet.midp.Host;
import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.DataInputStream;
import java.io.DataOutputStream;
import java.io.IOException;
import java.util.Vector;

public class RecordStore {
  private static final int MAGIC = 0x524d5331; // RMS1
  private static final Object LOCK = new Object();
  private static Vector stores;

  private static final class Record {
    final int id;
    final byte[] data;
    Record(int id, byte[] data) { this.id = id; this.data = data; }
  }

  private final String name;
  private final Vector records = new Vector();
  private int nextId = 1;
  private int opens;
  private int revision;

  private RecordStore(String name) { this.name = name; }

  private static void load() throws RecordStoreException {
    if (stores != null) return;
    byte[] blob = new byte[Host.rmsCapacity()];
    int len = Host.rmsLoad(blob);
    if (len < 0) throw new RecordStoreException("Could not read RMS");
    Vector loaded = new Vector();
    if (len != 0) {
      try {
        DataInputStream in = new DataInputStream(new ByteArrayInputStream(blob, 0, len));
        if (in.readInt() != MAGIC) throw new IOException();
        int count = in.readUnsignedShort();
        for (int i = 0; i < count; i++) {
          RecordStore store = new RecordStore(in.readUTF());
          store.nextId = in.readInt();
          int records = in.readUnsignedShort(), lastId = 0;
          for (int j = 0; j < records; j++) {
            int id = in.readInt(), size = in.readUnsignedShort();
            if (id <= lastId || id >= store.nextId || size > in.available()) throw new IOException();
            byte[] data = new byte[size];
            in.readFully(data);
            store.records.addElement(new Record(id, data));
            lastId = id;
          }
          loaded.addElement(store);
        }
        if (in.available() != 0) throw new IOException();
      } catch (IOException error) {
        throw new RecordStoreException("Invalid RMS data");
      }
    }
    stores = loaded;
  }

  private static void persist() throws RecordStoreException {
    ByteArrayOutputStream bytes = new ByteArrayOutputStream();
    DataOutputStream out = new DataOutputStream(bytes);
    int capacity = Host.rmsCapacity();
    try {
      out.writeInt(MAGIC);
      out.writeShort(stores.size());
      for (int i = 0; i < stores.size(); i++) {
        RecordStore store = (RecordStore) stores.elementAt(i);
        out.writeUTF(store.name);
        out.writeInt(store.nextId);
        out.writeShort(store.records.size());
        for (int j = 0; j < store.records.size(); j++) {
          Record record = (Record) store.records.elementAt(j);
          if (record.data.length > capacity - bytes.size() - 6) throw new RecordStoreFullException();
          out.writeInt(record.id);
          out.writeShort(record.data.length);
          out.write(record.data, 0, record.data.length);
        }
        if (bytes.size() > capacity) throw new RecordStoreFullException();
      }
    } catch (IOException error) {
      throw new RecordStoreException("Could not encode RMS");
    }
    if (bytes.size() > capacity) throw new RecordStoreFullException();
    byte[] blob = bytes.toByteArray();
    if (Host.rmsStore(blob) != blob.length) throw new RecordStoreException("Could not write RMS");
  }

  private static int find(String name) {
    for (int i = 0; i < stores.size(); i++)
      if (((RecordStore) stores.elementAt(i)).name.equals(name)) return i;
    return -1;
  }

  public static RecordStore openRecordStore(String name, boolean create) throws RecordStoreException {
    if (name == null || name.length() == 0 || name.length() > 32) throw new IllegalArgumentException();
    synchronized (LOCK) {
      load();
      int index = find(name);
      RecordStore store;
      if (index >= 0) {
        store = (RecordStore) stores.elementAt(index);
      } else {
        if (!create) throw new RecordStoreNotFoundException(name);
        store = new RecordStore(name);
        stores.addElement(store);
        try { persist(); }
        catch (RecordStoreException error) {
          stores.removeElementAt(stores.size() - 1);
          throw error;
        }
      }
      store.opens++;
      return store;
    }
  }

  public static void deleteRecordStore(String name) throws RecordStoreException {
    synchronized (LOCK) {
      load();
      int index = find(name);
      if (index < 0) throw new RecordStoreNotFoundException(name);
      RecordStore store = (RecordStore) stores.elementAt(index);
      if (store.opens != 0) throw new RecordStoreException("Record store is open");
      stores.removeElementAt(index);
      try { persist(); }
      catch (RecordStoreException error) {
        stores.insertElementAt(store, index);
        throw error;
      }
    }
  }

  public static String[] listRecordStores() {
    synchronized (LOCK) {
      try { load(); }
      catch (RecordStoreException error) { return null; }
      if (stores.isEmpty()) return null;
      String[] names = new String[stores.size()];
      for (int i = 0; i < names.length; i++) names[i] = ((RecordStore) stores.elementAt(i)).name;
      return names;
    }
  }

  private void checkOpen() throws RecordStoreNotOpenException {
    if (opens == 0) throw new RecordStoreNotOpenException();
  }

  private int recordIndex(int id) throws InvalidRecordIDException {
    for (int i = 0; i < records.size(); i++)
      if (((Record) records.elementAt(i)).id == id) return i;
    throw new InvalidRecordIDException();
  }

  private static byte[] copy(byte[] data, int offset, int size) {
    if (size < 0 || offset < 0 || offset > (data == null ? 0 : data.length) - size)
      throw new ArrayIndexOutOfBoundsException();
    byte[] result = new byte[size];
    if (size != 0) System.arraycopy(data, offset, result, 0, size);
    return result;
  }

  public void closeRecordStore() throws RecordStoreNotOpenException, RecordStoreException {
    synchronized (LOCK) {
      checkOpen();
      opens--;
    }
  }

  public int addRecord(byte[] data, int offset, int size) throws RecordStoreException {
    synchronized (LOCK) {
      checkOpen();
      if (size > Host.rmsCapacity() || nextId == Integer.MAX_VALUE) throw new RecordStoreFullException();
      int id = nextId;
      records.addElement(new Record(id, copy(data, offset, size)));
      nextId++;
      try { persist(); }
      catch (RecordStoreException error) {
        nextId--;
        records.removeElementAt(records.size() - 1);
        throw error;
      }
      revision++;
      return id;
    }
  }

  public void setRecord(int id, byte[] data, int offset, int size) throws RecordStoreException {
    synchronized (LOCK) {
      checkOpen();
      int index = recordIndex(id);
      if (size > Host.rmsCapacity()) throw new RecordStoreFullException();
      Record old = (Record) records.elementAt(index);
      records.setElementAt(new Record(id, copy(data, offset, size)), index);
      try { persist(); }
      catch (RecordStoreException error) {
        records.setElementAt(old, index);
        throw error;
      }
      revision++;
    }
  }

  public byte[] getRecord(int id) throws RecordStoreException {
    synchronized (LOCK) {
      checkOpen();
      byte[] data = ((Record) records.elementAt(recordIndex(id))).data;
      return data.length == 0 ? null : copy(data, 0, data.length);
    }
  }

  public int getRecord(int id, byte[] buffer, int offset) throws RecordStoreException {
    synchronized (LOCK) {
      checkOpen();
      byte[] data = ((Record) records.elementAt(recordIndex(id))).data;
      System.arraycopy(data, 0, buffer, offset, data.length);
      return data.length;
    }
  }

  public int getNumRecords() throws RecordStoreNotOpenException {
    synchronized (LOCK) {
      checkOpen();
      return records.size();
    }
  }

  public RecordEnumeration enumerateRecords(RecordFilter filter, RecordComparator comparator, boolean update)
      throws RecordStoreNotOpenException {
    synchronized (LOCK) {
      checkOpen();
      return new Enumeration(filter, comparator, update);
    }
  }

  private final class Enumeration implements RecordEnumeration {
    private final RecordFilter filter;
    private final RecordComparator comparator;
    private Vector matches;
    private boolean update, destroyed;
    private int cursor, seenRevision;

    Enumeration(RecordFilter filter, RecordComparator comparator, boolean update) {
      this.filter = filter;
      this.comparator = comparator;
      this.update = update;
      rebuild();
    }

    private void check() {
      if (destroyed) throw new IllegalStateException();
      if (update && seenRevision != revision) {
        int oldCursor = cursor;
        rebuild();
        cursor = Math.min(oldCursor, matches.size());
      }
    }

    public void rebuild() {
      synchronized (LOCK) {
        if (destroyed) throw new IllegalStateException();
        Vector found = new Vector();
        for (int i = 0; i < records.size(); i++) {
          Record record = (Record) records.elementAt(i);
          if (filter != null && !filter.matches(copy(record.data, 0, record.data.length))) continue;
          int at = found.size();
          if (comparator != null) {
            while (at > 0) {
              byte[] previous = ((Record) found.elementAt(at - 1)).data;
              if (comparator.compare(copy(previous, 0, previous.length),
                                     copy(record.data, 0, record.data.length)) != RecordComparator.FOLLOWS) break;
              at--;
            }
          }
          found.insertElementAt(record, at);
        }
        matches = found;
        seenRevision = revision;
        cursor = 0;
      }
    }

    public int numRecords() { synchronized (LOCK) { check(); return matches.size(); } }
    public boolean hasNextElement() { synchronized (LOCK) { check(); return cursor < matches.size(); } }
    public boolean hasPreviousElement() { synchronized (LOCK) { check(); return cursor > 0; } }
    public void reset() { synchronized (LOCK) { check(); cursor = 0; } }
    public boolean isKeptUpdated() { synchronized (LOCK) { check(); return update; } }
    public void keepUpdated(boolean enabled) {
      synchronized (LOCK) {
        check();
        if (enabled && !update) rebuild();
        update = enabled;
      }
    }
    public void destroy() { synchronized (LOCK) { destroyed = true; matches = null; } }

    public int nextRecordId() throws InvalidRecordIDException {
      synchronized (LOCK) {
        if (!hasNextElement()) throw new InvalidRecordIDException();
        return ((Record) matches.elementAt(cursor++)).id;
      }
    }
    public int previousRecordId() throws InvalidRecordIDException {
      synchronized (LOCK) {
        if (!hasPreviousElement()) throw new InvalidRecordIDException();
        return ((Record) matches.elementAt(--cursor)).id;
      }
    }
    public byte[] nextRecord() throws RecordStoreException {
      synchronized (LOCK) { checkOpen(); return getRecord(nextRecordId()); }
    }
    public byte[] previousRecord() throws RecordStoreException {
      synchronized (LOCK) { checkOpen(); return getRecord(previousRecordId()); }
    }
  }
}
