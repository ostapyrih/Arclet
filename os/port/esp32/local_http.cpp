// The library dashboard needs one connection at a time and no HTTP server task.
#include <lwip/sockets.h>

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include "hal/hal.h"
#include "hal/net.h"

namespace arclet::hal::net {
namespace {
int listener = -1, client = -1;
uint32_t connected_at;
constexpr size_t kHeaderSize = 2048;
char *header = nullptr;
size_t used;

void closeClient() {
  if (client >= 0) close(client);
  client = -1;
}

bool sendAll(int fd, const char *data, size_t size) {
  while (size) {
    const int n = send(fd, data, size, 0);
    if (n <= 0) return false;
    size -= n;
    data += n;
  }
  return true;
}

struct Connection { int fd; const char *prefetched; size_t pending; };

bool readBody(void *ctx, uint8_t *data, size_t size) {
  auto &c = *static_cast<Connection *>(ctx);
  while (size && c.pending) {
    *data++ = uint8_t(*c.prefetched++);
    c.pending--;
    size--;
  }
  const uint32_t start = hal::millis();
  while (size) {
    const int n = recv(c.fd, data, size, 0);
    if (n <= 0 || hal::millis() - start > 2000) return false;
    data += n;
    size -= n;
  }
  return true;
}

void reply(void *ctx, const char *status, const char *type, const char *data, size_t size) {
  char text[320];
  const int len = snprintf(text, sizeof text,
                           "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %u\r\n"
                           "Connection: close\r\nCache-Control: no-store\r\n"
                           "Referrer-Policy: no-referrer\r\nX-Content-Type-Options: nosniff\r\n\r\n",
                           status, type, unsigned(size));
  const int fd = static_cast<Connection *>(ctx)->fd;
  if (len > 0 && size_t(len) < sizeof text && sendAll(fd, text, size_t(len))) sendAll(fd, data, size);
}

void dispatch(char *end, LocalHandler handler) {
  Connection c{client, end + 4, used - size_t(end + 4 - header)};
  auto bad = [&] { reply(&c, "400 Bad Request", "text/plain", "Bad request", 11); };
  *end = 0;
  char *line = strstr(header, "\r\n");
  if (line) *line = 0;
  char *path = strchr(header, ' ');
  if (!path) return bad();
  *path++ = 0;
  char *version = strchr(path, ' ');
  if (!version || path[0] != '/') return bad();
  *version++ = 0;
  const bool post = strcmp(header, "POST") == 0;
  if ((!post && strcmp(header, "GET") != 0) || strncmp(version, "HTTP/1.", 7) != 0) return bad();
  uint32_t size = 0;
  bool has_length = false;
  const char *origin = "";
  while (line) {
    char *field = line + 2;
    line = strstr(field, "\r\n");
    if (line) *line = 0;
    char *value = strchr(field, ':');
    if (!value) return bad();
    *value++ = 0;
    while (*value == ' ' || *value == '\t') value++;
    if (strcasecmp(field, "Transfer-Encoding") == 0) return bad();
    if (strcasecmp(field, "Origin") == 0) origin = value;
    if (strcasecmp(field, "Content-Length") == 0) {
      if (has_length || !*value) return bad();
      has_length = true;
      for (; *value; value++) {
        if (*value < '0' || *value > '9' || size > 1000000) return bad();
        size = size * 10 + uint32_t(*value - '0');
      }
    }
  }
  if ((post && !has_length) || (!post && size) || c.pending > size) return bad();
  handler({path, origin, post, size, readBody, reply, &c});
}
}  // namespace

bool localStart(const char *address) {
  localStop();
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(80);
  if (inet_pton(AF_INET, address, &addr.sin_addr) != 1) return false;
  listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (listener < 0) return false;
  int reuse = 1;
  setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof reuse);
  if (!bind(listener, reinterpret_cast<sockaddr *>(&addr), sizeof addr) && !listen(listener, 2) &&
      fcntl(listener, F_SETFL, O_NONBLOCK) >= 0) {
    header = static_cast<char *>(malloc(kHeaderSize));
    if (header) return true;
  }
  localStop();
  return false;
}

void localPoll(LocalHandler handler) {
  if (listener < 0) return;
  if (client < 0) {
    client = accept(listener, nullptr, nullptr);
    if (client < 0) return;
    used = 0;
    connected_at = hal::millis();
    if (fcntl(client, F_SETFL, O_NONBLOCK) < 0) return closeClient();
  }
  const int n = recv(client, header + used, kHeaderSize - 1 - used, 0);
  if (n <= 0) {
    if (n == 0 || (errno != EAGAIN && errno != EWOULDBLOCK) || hal::millis() - connected_at > 2000)
      closeClient();
    return;
  }
  used += size_t(n);
  header[used] = 0;
  char *end = strstr(header, "\r\n\r\n");
  if (!end) {
    if (used == kHeaderSize - 1) closeClient();
    return;
  }
  const timeval timeout{2, 0};
  if (fcntl(client, F_SETFL, 0) >= 0 &&
      !setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout) &&
      !setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout)) dispatch(end, handler);
  closeClient();
}

void localStop() {
  closeClient();
  if (listener >= 0) close(listener);
  listener = -1;
  free(header);
  header = nullptr;
}
}  // namespace arclet::hal::net
