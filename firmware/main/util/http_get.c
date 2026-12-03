#include "http_get.h"

#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "membudget.h"

static const char *TAG = "http";

/* For logs: scheme, host and path only. Query strings carry the Last.fm API
 * key and the home coordinates, which must never reach the serial log. */
static const char *safe_url(const char *url)
{
    static char buf[96];
    size_t n = strcspn(url, "?");
    snprintf(buf, sizeof(buf), "%.*s%s", (int)(n < 80 ? n : 80), url, url[n] ? "?…" : "");
    return buf;
}

static esp_http_client_handle_t make_client(const char *url)
{
    esp_http_client_config_t cfg = {
        .url = url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 20000,
        .buffer_size = 2048,
        .buffer_size_tx = 1024,
        .keep_alive_enable = false,
        .disable_auto_redirect = false,
        .user_agent = "deskclock/1.0",
    };
    if (!membudget_tls_begin()) {
        return NULL;
    }
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) {
        membudget_tls_end();
    }
    return c;
}

int http_get(const char *url, char *buf, size_t len)
{
    if (!buf || len < 2) {
        return -1;
    }
    esp_http_client_handle_t c = make_client(url);
    if (!c) {
        return -1;
    }

    int total = -1;
    esp_err_t oerr = esp_http_client_open(c, 0);
    if (oerr != ESP_OK) {
        ESP_LOGW(TAG, "open failed (%s errno %d) heap %u largest %u: %s",
                 esp_err_to_name(oerr), esp_http_client_get_errno(c),
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT), safe_url(url));
        goto out;
    }
    int64_t content_len = esp_http_client_fetch_headers(c);
    int status = esp_http_client_get_status_code(c);
    if (status != 200) {
        ESP_LOGW(TAG, "HTTP %d: %s", status, safe_url(url));
        goto out;
    }
    if (content_len >= (int64_t)len) {
        ESP_LOGW(TAG, "response %lld too large for %u: %s",
                 (long long)content_len, (unsigned)len, safe_url(url));
        goto out;
    }

    size_t used = 0;
    while (used + 1 < len) {
        int r = esp_http_client_read(c, buf + used, len - used - 1);
        if (r < 0) {
            ESP_LOGW(TAG, "read error: %s", safe_url(url));
            goto out;
        }
        if (r == 0) {
            break;
        }
        used += (size_t)r;
    }
    buf[used] = '\0';
    total = (int)used;

out:
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    membudget_tls_end();
    return total;
}

int http_get_lines(const char *url, bool (*line_cb)(char *line, void *ctx), void *ctx)
{
    esp_http_client_handle_t c = make_client(url);
    if (!c) {
        return -1;
    }

    int rc = -1;
    char chunk[1024];
    char line[768];
    size_t line_len = 0;
    bool stop = false;

    esp_err_t oerr = esp_http_client_open(c, 0);
    if (oerr != ESP_OK) {
        ESP_LOGW(TAG, "open failed (%s errno %d) heap %u largest %u: %s",
                 esp_err_to_name(oerr), esp_http_client_get_errno(c),
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT), safe_url(url));
        goto out;
    }
    esp_http_client_fetch_headers(c);
    int status = esp_http_client_get_status_code(c);
    if (status != 200) {
        ESP_LOGW(TAG, "HTTP %d: %s", status, safe_url(url));
        goto out;
    }

    while (!stop) {
        int r = esp_http_client_read(c, chunk, sizeof(chunk));
        if (r < 0) {
            ESP_LOGW(TAG, "read error: %s", safe_url(url));
            goto out;
        }
        if (r == 0) {
            break;
        }
        for (int i = 0; i < r; i++) {
            char ch = chunk[i];
            if (ch == '\n') {
                line[line_len] = '\0';
                if (line_len > 0 && !line_cb(line, ctx)) {
                    stop = true;
                    break;
                }
                line_len = 0;
            } else if (ch != '\r') {
                if (line_len + 1 < sizeof(line)) {
                    line[line_len++] = ch;
                } else {
                    /* overlong line: drop it */
                    line_len = 0;
                }
            }
        }
    }
    if (!stop && line_len > 0) {
        line[line_len] = '\0';
        line_cb(line, ctx);
    }
    rc = 0;

out:
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    membudget_tls_end();
    return rc;
}

int http_get_file(const char *url, const char *path)
{
    esp_http_client_handle_t c = make_client(url);
    if (!c) {
        return -1;
    }
    int rc = -1;
    esp_err_t oerr = esp_http_client_open(c, 0);
    if (oerr != ESP_OK) {
        ESP_LOGW(TAG, "open failed (%s errno %d) heap %u largest %u: %s",
                 esp_err_to_name(oerr), esp_http_client_get_errno(c),
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT), safe_url(url));
        goto out;
    }
    esp_http_client_fetch_headers(c);
    if (esp_http_client_get_status_code(c) != 200) {
        ESP_LOGW(TAG, "HTTP %d: %s", esp_http_client_get_status_code(c), safe_url(url));
        goto out;
    }
    FILE *f = fopen(path, "wb");
    if (!f) {
        ESP_LOGE(TAG, "cannot write %s", path);
        goto out;
    }
    char buf[2048];
    size_t total = 0;
    for (;;) {
        int r = esp_http_client_read(c, buf, sizeof(buf));
        if (r <= 0) {
            break;
        }
        if (fwrite(buf, 1, (size_t)r, f) != (size_t)r) {
            fclose(f);
            remove(path);
            goto out;
        }
        total += (size_t)r;
    }
    fclose(f);
    if (total > 0) {
        rc = 0;
    } else {
        remove(path);
    }

out:
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    membudget_tls_end();
    return rc;
}
