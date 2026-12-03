#pragma once
#include "esp_http_server.h"

/* httpd_req_recv that gives up after two receive timeouts (~20 s with the
 * server's 10 s recv_wait_timeout). Retrying timeouts forever wedged the
 * single HTTP task whenever a sender vanished mid-upload (phone left Wi-Fi):
 * the clock stopped answering every request until a reset. Returns > 0 bytes,
 * or <= 0 on error, close or timeout. */
static inline int recv_bounded(httpd_req_t *req, char *buf, size_t len)
{
    for (int tries = 0; tries < 2; tries++) {
        int r = httpd_req_recv(req, buf, len);
        if (r != HTTPD_SOCK_ERR_TIMEOUT) {
            return r;
        }
    }
    return HTTPD_SOCK_ERR_TIMEOUT;
}
