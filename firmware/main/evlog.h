#pragma once
#include <stdint.h>
#include "cJSON.h"

/* Event log: the last 32 things that matter for reliability (boots and why,
 * Wi-Fi drops with the driver's reason code, lost IP, setup hotspot, offline
 * reboots, watchdog actions, low heap). Kept in RAM, saved to NVS on
 * restarts and at most every 5 minutes otherwise. GET /log. */
typedef enum {
    EV_BOOT = 1,        /* code: esp_reset_reason_t */
    EV_WIFI_DISC,       /* code: wifi_err_reason_t */
    EV_GOT_IP,
    EV_LOST_IP,
    EV_HOTSPOT_ON,
    EV_HOTSPOT_OFF,
    EV_OFFLINE_REBOOT,
    EV_WIFI_KICK,       /* watchdog rejoined the AP */
    EV_HANG,            /* code: 1 ui, 2 net, 3 http, 4 wifi */
    EV_LOW_HEAP,        /* code: free bytes / 64 */
    EV_REBOOT_CMD,      /* code: 1 reboot, 2 update */
} ev_type_t;

void evlog_init(void);
void evlog_add(ev_type_t type, uint32_t code);
void evlog_flush(void);           /* write to NVS now (before a restart) */
void evlog_tick(void);            /* from the net loop: periodic save */
cJSON *evlog_json(void);          /* newest first */
