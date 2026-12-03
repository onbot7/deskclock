#include "diag.h"

#include "esp_log.h"
#include "esp_system.h"
#include "nvs.h"

static const char *TAG = "diag";
static esp_reset_reason_t s_reason;
static uint32_t s_boots, s_crashes;

static bool is_crash(esp_reset_reason_t r)
{
    return r == ESP_RST_PANIC || r == ESP_RST_INT_WDT || r == ESP_RST_TASK_WDT ||
           r == ESP_RST_WDT || r == ESP_RST_BROWNOUT;
}

const char *diag_reset_str(void)
{
    switch (s_reason) {
    case ESP_RST_POWERON:  return "power on";
    case ESP_RST_EXT:      return "reset pin";
    case ESP_RST_SW:       return "software";
    case ESP_RST_PANIC:    return "crash";
    case ESP_RST_INT_WDT:  return "interrupt watchdog";
    case ESP_RST_TASK_WDT: return "task watchdog";
    case ESP_RST_WDT:      return "watchdog";
    case ESP_RST_DEEPSLEEP: return "deep sleep";
    case ESP_RST_BROWNOUT: return "brownout";
    case ESP_RST_SDIO:     return "sdio";
    default:               return "unknown";
    }
}

uint32_t diag_boots(void)   { return s_boots; }
uint32_t diag_crashes(void) { return s_crashes; }

void diag_init(void)
{
    s_reason = esp_reset_reason();
    nvs_handle_t h;
    if (nvs_open("diag", NVS_READWRITE, &h) == ESP_OK) {
        nvs_get_u32(h, "boots", &s_boots);
        nvs_get_u32(h, "crashes", &s_crashes);
        s_boots++;
        if (is_crash(s_reason)) {
            s_crashes++;
        }
        nvs_set_u32(h, "boots", s_boots);
        nvs_set_u32(h, "crashes", s_crashes);
        nvs_commit(h);
        nvs_close(h);
    }
    ESP_LOGW(TAG, "reset: %s (boot %u, crashes %u)", diag_reset_str(),
             (unsigned)s_boots, (unsigned)s_crashes);
}
