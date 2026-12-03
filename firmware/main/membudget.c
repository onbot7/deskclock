#include "membudget.h"

#include "esp_heap_caps.h"
#include "esp_log.h"

#define TLS_FREE    (34 * 1024)   /* free heap needed to start a handshake */
#define TLS_BLOCK   (16 * 1024)   /* largest block needed (record buffers, certs) */
#define UPLOAD_FLOOR (20 * 1024)  /* left free after an upload's buffers */

static const char *TAG = "mem";
static volatile int s_tls;

static size_t free_now(void)
{
    return heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

static size_t block_now(void)
{
    return heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

bool membudget_tls_begin(void)
{
    size_t fr = free_now(), bl = block_now();
    if (fr < TLS_FREE || bl < TLS_BLOCK) {
        ESP_LOGW(TAG, "HTTPS deferred: free %u, largest %u", (unsigned)fr, (unsigned)bl);
        return false;
    }
    s_tls++;
    return true;
}

void membudget_tls_end(void)
{
    if (s_tls > 0) {
        s_tls--;
    }
}

bool membudget_upload_refused(size_t need)
{
    size_t fr = free_now(), bl = block_now();
    /* small bodies (song map, a text line) may pass during HTTPS when there is room */
    bool refuse = (s_tls > 0 && need > 2048) || fr < need + UPLOAD_FLOOR || bl < need + 256;
    if (refuse) {
        ESP_LOGW(TAG, "upload of %u refused: tls %d, free %u, largest %u", (unsigned)need, s_tls,
                 (unsigned)fr, (unsigned)bl);
    }
    return refuse;
}
