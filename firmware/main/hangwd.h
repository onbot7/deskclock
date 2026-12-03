#pragma once
#include <stdint.h>

typedef struct {
    uint32_t magic;
    char reason[8];             /* ui, net, http, wifi */
    uint32_t ui_age_ms, net_age_ms;
    uint32_t heap_free, heap_min, heap_largest;
    uint32_t net_fail;
    uint32_t uptime_s;
} hangwd_record_t;

/* Start the hang watchdog (after Wi-Fi/lwIP init). */
void hangwd_start(void);
/* Around every HTTP handler (http_server.c wraps them all). */
void hangwd_http_enter(void);
void hangwd_http_exit(void);
/* Called from the UI tick on the LVGL task. */
void hangwd_ui_beat(void);
/* What the previous boot saw when it aborted on a hang, or NULL. */
const hangwd_record_t *hangwd_last(void);
