// Arduboy EEPROM: 1 KB like the ATmega32U4, kept as one save record of the game
// (SystemApi save slot ARC_SAVE_EEPROM). Loaded on first access; every change is
// handed to the system, which writes it to flash a moment later and on exit.
#pragma once
#include <arclet/system_api.h>
#include <stdint.h>
#include <string.h>

#define E2END 0x3FF

class EEPROMClass;

// What EEPROM[addr] returns: reads like a byte, assignment writes through.
struct EERef {
  EEPROMClass *e;
  int addr;
  operator uint8_t() const;
  EERef &operator=(uint8_t v);
  EERef &operator=(const EERef &o) { return *this = uint8_t(o); }
  EERef &operator+=(uint8_t v) { return *this = uint8_t(*this + v); }
  EERef &operator-=(uint8_t v) { return *this = uint8_t(*this - v); }
  EERef &operator|=(uint8_t v) { return *this = uint8_t(*this | v); }
  EERef &operator&=(uint8_t v) { return *this = uint8_t(*this & v); }
  EERef &operator++() { return *this += 1; }
  EERef &operator--() { return *this -= 1; }
};

class EEPROMClass {
 public:
  uint8_t read(int addr);
  void write(int addr, uint8_t v);
  void update(int addr, uint8_t v) { write(addr, v); }
  uint16_t length() const { return E2END + 1; }
  EERef operator[](int addr) { return EERef{this, addr}; }
  template <class T> T &get(int addr, T &t) {
    if (addr >= 0 && addr + sizeof(T) <= sizeof(data_)) {
      load();
      memcpy(&t, data_ + addr, sizeof(T));
    }
    return t;
  }
  template <class T> const T &put(int addr, const T &t) {
    if (addr >= 0 && addr + sizeof(T) <= sizeof(data_)) {
      load();
      if (memcmp(data_ + addr, &t, sizeof(T)) != 0) {
        memcpy(data_ + addr, &t, sizeof(T));
        store();
      }
    }
    return t;
  }
  void begin() {}
  void commit() {}

 private:
  void load();
  void store();
  bool loaded_ = false;
  uint8_t data_[E2END + 1];
};

inline EERef::operator uint8_t() const { return e->read(addr); }
inline EERef &EERef::operator=(uint8_t v) {
  e->write(addr, v);
  return *this;
}

extern EEPROMClass EEPROM;
