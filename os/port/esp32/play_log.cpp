#include "hal/play_log.h"
#include "hal/storage.h"
#include "profiles.h"

#include <cerrno>
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

namespace arclet::hal::playlog {
namespace {
constexpr char root[] = "/fs/playtime";
constexpr uint64_t reserveBytes = 32 * 1024;
void pathname(char (&out)[24], int profile, uint8_t slot) {
  snprintf(out, sizeof out, "%s/p%u/%02u", root, unsigned(profile), unsigned(slot));
}
bool valid(int profile, uint8_t slot) {
  return profile >= 0 && profile < Profiles::limit && slot < 2 * slots && available();
}
bool put(int fd, const void *data, size_t len) {
  if (fd < 0) return false;
  const bool saved = write(fd, data, len) == ssize_t(len) && fsync(fd) == 0;
  return close(fd) == 0 && saved;
}
bool absentAfterUnlink(const char *path) {
  return unlink(path) == 0 || errno == ENOENT;
}
bool directory(const char *path) {
  if (::mkdir(path, 0775) == 0) return true;
  struct stat s{};
  return errno == EEXIST && stat(path, &s) == 0 && S_ISDIR(s.st_mode);
}
}

bool available() { return fsStorage().mounted(); }

bool admit(int profile) {
  if (profile < 0 || profile >= Profiles::limit || !available()) return false;
  const auto fs = fsStorage().usage();
  if (fs.total <= fs.used || fs.total - fs.used < reserveBytes || !directory(root)) return false;
  char parent[22];
  snprintf(parent, sizeof parent, "%s/p%u", root, unsigned(profile));
  return directory(parent);
}

int read(int profile, uint8_t slot, void *out, size_t max) {
  if (!valid(profile, slot)) return -1;
  char path[24];
  pathname(path, profile, slot);
  const int fd = open(path, O_RDONLY);
  if (fd < 0) return errno == ENOENT ? missing : -1;
  const ssize_t len = ::read(fd, out, max);
  return close(fd) == 0 ? int(len) : -1;
}

bool replace(int profile, uint8_t slot, const void *bytes, size_t len) {
  if (!valid(profile, slot)) return false;
  char path[24];
  pathname(path, profile, slot);
  return put(open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600),bytes,len);
}

bool append(int profile, uint8_t slot, uint8_t marker) {
  if (!valid(profile, slot)) return false;
  char path[24];
  pathname(path, profile, slot);
  return put(open(path, O_WRONLY | O_APPEND), &marker, 1);
}

bool remove(int profile, uint8_t slot) {
  if (!valid(profile, slot)) return false;
  char path[24];
  pathname(path, profile, slot);
  return absentAfterUnlink(path);
}
}
