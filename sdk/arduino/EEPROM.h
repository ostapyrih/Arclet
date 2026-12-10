// EEPROM emulation: 1 KB like the ATmega32U4. Kept in module RAM for now;
// persistence (RAM shadow + deferred atomic write, spec Phase 2) comes with storage.
#pragma once
#include <stdint.h>
#include <string.h>

#define E2END 0x3FF

class EEPROMClass {
 public:
  uint8_t read(int addr) const { return in(addr) ? data_[addr] : 0xFF; }
  void write(int addr, uint8_t v) { if (in(addr)) data_[addr] = v; }
  void update(int addr, uint8_t v) { write(addr, v); }
  uint16_t length() const { return sizeof(data_); }
  uint8_t &operator[](int addr) { return data_[addr & E2END]; }
  template <class T> T &get(int addr, T &t) const {
    if (addr >= 0 && addr + sizeof(T) <= sizeof(data_)) memcpy(&t, data_ + addr, sizeof(T));
    return t;
  }
  template <class T> const T &put(int addr, const T &t) {
    if (addr >= 0 && addr + sizeof(T) <= sizeof(data_)) memcpy(data_ + addr, &t, sizeof(T));
    return t;
  }
  void begin() {}
  EEPROMClass() { memset(data_, 0xFF, sizeof(data_)); }  // erased EEPROM reads 0xFF

 private:
  static bool in(int a) { return a >= 0 && a <= E2END; }
  uint8_t data_[E2END + 1];
};

extern EEPROMClass EEPROM;
