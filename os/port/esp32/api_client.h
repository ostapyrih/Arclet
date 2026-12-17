#pragma once
// The ESP32 port's one client for Arclet Network (net.cpp). Other port code that talks
// to Arclet Network goes through it, so it shares the TLS session and the open
// connection instead of paying a full handshake. Network task only.
#include <esp_http_client.h>
#include <stdint.h>

namespace arclet::hal::net::api {

using HeaderSink = void (*)(void *ctx, const char *name, const char *value);

// Points the client at url. content_type nullptr sends none. A connection idle for
// max_idle_ms or longer is closed first (the next open resumes the session).
// reused: the request goes over a connection already open.
esp_http_client_handle_t begin(const char *url, esp_http_client_method_t method, int timeout_ms, bool &reused,
                               const char *content_type, uint32_t max_idle_ms = UINT32_MAX);
bool open(esp_http_client_handle_t c, size_t length, bool reused);
// Response headers of the current request go to sink until done().
void watchHeaders(HeaderSink sink, void *ctx);
// Ends the request: keep the connection only after a complete reply on a persistent one.
// answered: the reply's headers came, so the rest of it is read away when not kept.
void done(esp_http_client_handle_t c, bool keep, bool answered);

}  // namespace arclet::hal::net::api
