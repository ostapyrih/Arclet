// Files and settings. Two file volumes: "storage" (saves, system files) and
// "games" (installed .arc modules). Settings are small typed values (NVS on ESP32).
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include <string>
#include <vector>

namespace arclet::hal {

constexpr size_t kFileStreamChunk = 256;

class Fs {
 public:
  virtual ~Fs() = default;
  virtual bool mounted() = 0;
  virtual bool exists(const char *path) = 0;
  virtual bool read(const char *path, std::vector<uint8_t> &out) = 0;
  // A piece of a file: bytes read (0 past the end), or -1 if there is no such file.
  virtual int32_t readAt(const char *path, uint32_t offset, void *buf, uint32_t size) = 0;
  // tmp file + rename: after a power loss the old or the new content is there, never half.
  virtual bool writeAtomic(const char *path, const void *data, size_t len) = 0;
  // Truncate or create an unpublished staging file for incremental writes and verification.
  virtual FILE *openStage(const char *path) = 0;
  virtual FILE *openRead(const char *path) = 0;
  using Source = bool (*)(void *ctx, uint8_t *data, size_t size);
  // Stream exactly len bytes into an unpublished temporary file, then rename.
  virtual bool writeStreamAtomic(const char *path, size_t len, Source source, void *ctx) = 0;
  virtual bool renameFile(const char *from, const char *to) = 0;
  virtual bool remove(const char *path) = 0;
  virtual void mkdir(const char *path) = 0;
  struct Entry {
    std::string name;  // without the directory
    uint32_t size;
  };
  virtual std::vector<Entry> list(const char *dir) = 0;
  virtual uint32_t usedBytes() = 0;
  virtual uint32_t totalBytes() = 0;
};
Fs &fsStorage();
Fs &fsGames();
bool fsBegin();  // mounts both; formats an empty or broken volume

namespace kv {  // persistent settings
int32_t getInt(const char *key, int32_t fallback);
void setInt(const char *key, int32_t v);
std::string getStr(const char *key, const char *fallback);
void setStr(const char *key, const char *v);
void clearAll();
}  // namespace kv

}  // namespace arclet::hal
