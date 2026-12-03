#include "evlog.h"

#include <string.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "nvs.h"
#include "time_sync.h"

#define N 32

typedef struct {
    uint32_t epoch;     /* 0 = clock not set yet */
    uint32_t uptime_s;
    uint16_t code;
    uint8_t type;
    uint8_t boot;       /* low 8 bits of the boot number, to tell boots apart */
} ev_t;

static struct {
    uint16_t head, n;
    uint8_t boot;
    ev_t e[N];
} s_log;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static bool s_dirty;
static int64_t s_saved_us;

static const char *const k_names[] = {
    "", "boot", "wifi_disconnect", "got_ip", "lost_ip", "hotspot_on", "hotspot_off",
    "offline_reboot", "wifi_rejoin", "hang", "low_heap", "reboot_cmd",
};

void evlog_init(void)
{
    nvs_handle_t h;
    size_t len = sizeof(s_log);
    if (nvs_open("evlog", NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_blob(h, "log", &s_log, &len) != ESP_OK || len != sizeof(s_log) ||
            s_log.n > N || s_log.head >= N) {
            memset(&s_log, 0, sizeof(s_log));
        }
        nvs_close(h);
    }
    s_log.boot++;
}

void evlog_add(ev_type_t type, uint32_t code)
{
    ev_t e = {
        .epoch = (uint32_t)(time_epoch() > 1700000000 ? time_epoch() : 0),
        .uptime_s = (uint32_t)(esp_timer_get_time() / 1000000),
        .code = (uint16_t)(code > 0xFFFF ? 0xFFFF : code),
        .type = (uint8_t)type,
    };
    taskENTER_CRITICAL(&s_mux);
    e.boot = s_log.boot;
    s_log.e[s_log.head] = e;
    s_log.head = (uint16_t)((s_log.head + 1) % N);
    if (s_log.n < N) {
        s_log.n++;
    }
    s_dirty = true;
    taskEXIT_CRITICAL(&s_mux);
    ESP_LOGI("evlog", "%s %u", type < sizeof(k_names) / sizeof(k_names[0]) ? k_names[type] : "?",
             (unsigned)code);
}

void evlog_flush(void)
{
    typeof(s_log) copy;               /* ~400 B: callers have the stack */
    taskENTER_CRITICAL(&s_mux);
    copy = s_log;
    s_dirty = false;
    taskEXIT_CRITICAL(&s_mux);
    nvs_handle_t h;
    if (nvs_open("evlog", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_blob(h, "log", &copy, sizeof(copy));
        nvs_commit(h);
        nvs_close(h);
    }
    s_saved_us = esp_timer_get_time();
}

void evlog_tick(void)
{
    if (s_dirty && esp_timer_get_time() - s_saved_us > 5LL * 60 * 1000000) {
        evlog_flush();
    }
}

cJSON *evlog_json(void)
{
    static typeof(s_log) copy;
    taskENTER_CRITICAL(&s_mux);
    copy = s_log;
    taskEXIT_CRITICAL(&s_mux);
    cJSON *arr = cJSON_CreateArray();
    for (int k = 0; k < copy.n; k++) {
        const ev_t *e = &copy.e[(copy.head + N - 1 - k) % N];
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "type", e->type < sizeof(k_names) / sizeof(k_names[0]) ? k_names[e->type] : "?");
        cJSON_AddNumberToObject(o, "code", e->code);
        cJSON_AddNumberToObject(o, "t", e->epoch);
        cJSON_AddNumberToObject(o, "up", e->uptime_s);
        cJSON_AddNumberToObject(o, "boot", e->boot);
        cJSON_AddItemToArray(arr, o);
    }
    return arr;
}
