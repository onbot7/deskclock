#include "time_sync.h"

#include <stdio.h>
#include <stdlib.h>
#include "config.h"

#include <string.h>
#include <stdlib.h>
#include "esp_log.h"
#include "esp_sntp.h"
#include "esp_timer.h"

static const char *TAG = "time";
static volatile bool s_synced = false;

static void sntp_cb(struct timeval *tv)
{
    (void)tv;
    s_synced = true;
    ESP_LOGI(TAG, "SNTP synchronised");
}

void time_set_utc_offset(int offset_s)
{
    /* POSIX TZ inverts the sign: UTC+5:30 is "LOC-5:30" */
    int a = offset_s < 0 ? -offset_s : offset_s;
    char tz[24];
    snprintf(tz, sizeof(tz), "LOC%c%d:%02d", offset_s >= 0 ? '-' : '+', a / 3600, (a % 3600) / 60);
    setenv("TZ", tz, 1);
    tzset();
}

void time_sync_start(void)
{
    time_set_utc_offset(g_cfg.utc_offset_s);

    if (esp_sntp_enabled()) {
        return;
    }
    esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, "pool.ntp.org");
    esp_sntp_setservername(1, "time.cloudflare.com");
    esp_sntp_set_time_sync_notification_cb(sntp_cb);
    esp_sntp_init();
    ESP_LOGI(TAG, "SNTP started");
}

bool time_is_synced(void)
{
    if (!s_synced) {
        time_t now = time(NULL);
        if (now > 1700000000) {
            s_synced = true;
        }
    }
    return s_synced;
}

int64_t time_epoch(void)
{
    return (int64_t)time(NULL);
}

void time_get_local(struct tm *out)
{
    time_t now = time(NULL);
    localtime_r(&now, out);
}

const char *time_strftime(char *buf, size_t len, const char *fmt)
{
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    strftime(buf, len, fmt, &tm);
    return buf;
}
