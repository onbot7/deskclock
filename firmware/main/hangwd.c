#include "hangwd.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "evlog.h"
#include "esp_wifi.h"
#include "lwip/icmp.h"
#include "lwip/inet_chksum.h"
#include "lwip/ip.h"
#include "lwip/sockets.h"
#include "lwip/tcpip.h"

/* Hang watchdog. The clock has frozen with no panic: display, Wi-Fi and
 * HTTP all dead while the idle tasks (and so the task watchdog) were happy,
 * i.e. tasks blocked rather than spinning. This task watches two heartbeats:
 * the UI tick (LVGL task) and a no-op run through the lwIP thread, plus how
 * long the HTTP task has been inside one request. If one stops it records
 * what it saw in RTC memory (survives the reset) and aborts, so the core
 * dump holds every task's stack and the clock comes back on its own instead
 * of waiting for the reset button. It also pings the gateway every 20 s:
 * three misses while associated rejoin the AP, six restart the clock. */

#if CONFIG_DESKCLOCK_QEMU
/* emulated flash and CPU are several times slower (and share the host) */
#define HANG_S 60
#define HTTP_HANG_S 160
#else
#define HANG_S 15
#define HTTP_HANG_S 40         /* one request (bounded receives: ~20 s worst) */
#endif
#define WIFI_EVERY_S 20        /* gateway ping period */
#define WIFI_KICK_MISSES 3     /* 1 min: drop and rejoin the AP (again at 5 min) */
#define WIFI_RESTART_MISSES 45 /* 15 min without the gateway: restart */
#define MAGIC 0x48414E47u   /* "HANG" */
#define LOW_HEAP_FREE (10 * 1024)   /* restart when internal heap stays below this */
#define LOW_HEAP_BLOCK (4 * 1024)   /* ... or the largest free block does */
#define LOW_HEAP_S 60               /* ... for this many seconds in a row */

static RTC_NOINIT_ATTR hangwd_record_t s_rec;
static hangwd_record_t s_last;
static bool s_have_last;

static volatile int64_t s_ui_us, s_net_us, s_http_since;
static volatile uint32_t s_net_fail;

void hangwd_ui_beat(void)
{
    s_ui_us = esp_timer_get_time();
}

void hangwd_http_enter(void)
{
    s_http_since = esp_timer_get_time();
}

void hangwd_http_exit(void)
{
    s_http_since = 0;
}

/* One ICMP echo to the gateway; true if it answers within 1 s. Catches the
 * state seen on the clock where it stayed associated but no packet moved. */
static bool gateway_ping(void)
{
    esp_netif_t *nif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_ip_info_t ip;
    if (!nif || esp_netif_get_ip_info(nif, &ip) != ESP_OK || ip.gw.addr == 0) {
        return true;                    /* no IP yet: the Wi-Fi module handles that */
    }
    int fd = socket(AF_INET, SOCK_RAW, IP_PROTO_ICMP);
    if (fd < 0) {
        return true;                    /* no socket (memory): not a Wi-Fi verdict */
    }
    struct timeval tv = { .tv_sec = 1 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    struct sockaddr_in to = { .sin_family = AF_INET, .sin_addr.s_addr = ip.gw.addr };
    struct icmp_echo_hdr e = { 0 };
    ICMPH_TYPE_SET(&e, ICMP_ECHO);
    e.id = 0x4443;
    e.seqno = htons((uint16_t)(esp_timer_get_time() / 1000));
    e.chksum = inet_chksum(&e, sizeof(e));
    bool ok = false;
    if (sendto(fd, &e, sizeof(e), 0, (struct sockaddr *)&to, sizeof(to)) == sizeof(e)) {
        uint8_t buf[64];
        for (int tries = 0; tries < 4 && !ok; tries++) {
            int n = recv(fd, buf, sizeof(buf), 0);
            if (n < 0) {
                break;                  /* timeout */
            }
            if (n >= (int)(sizeof(struct ip_hdr) + sizeof(e))) {
                const struct ip_hdr *ih = (const struct ip_hdr *)buf;
                const struct icmp_echo_hdr *r = (const struct icmp_echo_hdr *)(buf + IPH_HL(ih) * 4);
                ok = ICMPH_TYPE(r) == ICMP_ER && r->id == e.id;
            }
        }
    }
    close(fd);
    return ok;
}

static void net_beat(void *arg)
{
    (void)arg;
    s_net_us = esp_timer_get_time();
}

static void task(void *arg)
{
    (void)arg;
    uint32_t heap_min = UINT32_MAX;
    int tick = 0, misses = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        int64_t now = esp_timer_get_time();
        uint32_t fr = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        if (fr < heap_min) {
            heap_min = fr;
        }
        if (tcpip_callback(net_beat, NULL) != ERR_OK) {
            s_net_fail++;               /* no memory for the message */
        }
        int64_t ui_age = s_ui_us ? now - s_ui_us : 0;
        int64_t net_age = s_net_us ? now - s_net_us : 0;
        int64_t http_age = s_http_since ? now - s_http_since : 0;
        const char *why = NULL;
        if (ui_age >= HANG_S * 1000000LL) {
            why = "ui";
        } else if (net_age >= HANG_S * 1000000LL) {
            why = "net";
        } else if (http_age >= HTTP_HANG_S * 1000000LL) {
            why = "http";
        }
        /* A new OTA build proves itself: 60 s up with an IP. Until then a
         * crash makes the bootloader fall back to the updater. */
        if (tick == 60) {
            esp_ota_mark_app_valid_cancel_rollback();
        }
        if (++tick % WIFI_EVERY_S == 0) {
            wifi_ap_record_t ap;
            if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK && !gateway_ping()) {
                misses++;
                ESP_LOGW("hangwd", "gateway ping missed (%d), heap %lu", misses, (unsigned long)fr);
                if (misses == WIFI_KICK_MISSES || misses == 5 * WIFI_KICK_MISSES) {
                    evlog_add(EV_WIFI_KICK, (uint32_t)misses);
                    esp_wifi_disconnect();      /* the Wi-Fi module reconnects */
                } else if (misses >= WIFI_RESTART_MISSES) {
                    why = "wifi";
                }
            } else {
                misses = 0;
            }
        }
        static int64_t low_logged;
        if (fr < 8 * 1024 && now - low_logged > 600LL * 1000000) {
            low_logged = now;
            evlog_add(EV_LOW_HEAP, fr / 64);
        }
        /* Safety net: short dips during a TLS download are normal, but a
         * heap that stays starved (leak or fragmentation) ends in a failed
         * allocation somewhere random. Restart cleanly instead, logged. */
        static int low_s;
        uint32_t largest = (uint32_t)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        low_s = (fr < LOW_HEAP_FREE || largest < LOW_HEAP_BLOCK) ? low_s + 1 : 0;
        if (!why && low_s >= LOW_HEAP_S) {
            why = "heap";
        }
        if (!why) {
            continue;
        }
        s_rec.magic = MAGIC;
        snprintf(s_rec.reason, sizeof(s_rec.reason), "%s", why);
        s_rec.ui_age_ms = (uint32_t)(ui_age / 1000);
        s_rec.net_age_ms = (uint32_t)(net_age / 1000);
        s_rec.heap_free = fr;
        s_rec.heap_min = heap_min;
        s_rec.heap_largest = (uint32_t)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        s_rec.net_fail = s_net_fail;
        s_rec.uptime_s = (uint32_t)(now / 1000000);
        ESP_LOGE("hangwd", "HANG (%s): ui %lu ms, net %lu ms, http %lu ms, heap %lu (min %lu, largest %lu)",
                 why, (unsigned long)s_rec.ui_age_ms, (unsigned long)s_rec.net_age_ms,
                 (unsigned long)(http_age / 1000), (unsigned long)fr, (unsigned long)heap_min,
                 (unsigned long)s_rec.heap_largest);
        evlog_add(EV_HANG, !strcmp(why, "ui") ? 1 : !strcmp(why, "net") ? 2 : !strcmp(why, "http") ? 3
                           : !strcmp(why, "wifi") ? 4 : 5);
        evlog_flush();
        if (strcmp(why, "wifi") == 0 || strcmp(why, "heap") == 0) {
            esp_restart();                  /* nothing to debug in a dump */
        }
        abort();
    }
}

void hangwd_start(void)
{
    if (s_rec.magic == MAGIC) {
        s_last = s_rec;
        s_have_last = true;
    }
    memset(&s_rec, 0, sizeof(s_rec));
    s_net_us = esp_timer_get_time();
    /* core 0, above lwIP's tcpip thread (18) but below Wi-Fi (23) */
    xTaskCreatePinnedToCore(task, "hangwd", 4096, NULL, 19, NULL, 0);
}

const hangwd_record_t *hangwd_last(void)
{
    return s_have_last ? &s_last : NULL;
}
