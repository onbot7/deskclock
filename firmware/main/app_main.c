#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "app_state.h"
#include "art.h"
#include "config.h"
#include "diag.h"
#include "hangwd.h"
#include "evlog.h"
#include "feeds_store.h"
#include "display.h"
#include "backlight.h"
#include "http_server.h"
#include "led.h"
#include "lastfm.h"
#include "time_sync.h"
#include "touch.h"
#include "wallpaper.h"
#include "ui/ui.h"
#include "usgs.h"
#include "weather.h"
#include "wifi.h"

static const char *TAG = "app";

static void net_task(void *arg)
{
    (void)arg;
    int64_t next_wx = 0;
    int64_t next_aqi = 0;
    int64_t offline_since = 0;
    bool was_online = false;
    bool was_synced_logged = false;

    for (;;) {
        int64_t now = esp_timer_get_time();

        /* city changed from an app: refetch weather + air quality right away */
        if (g_location_changed) {
            g_location_changed = false;
            next_wx = 0;
            next_aqi = 0;
        }

        if (wifi_has_ip()) {
            was_online = true;
            offline_since = 0;

            /* TLS certificate verification needs a real clock. Before SNTP
             * lands every HTTPS attempt fails with "certificate is not yet
             * valid" and wastes the largest heap block, so wait. SNTP usually
             * syncs within a few seconds of DHCP. */
            bool synced = time_is_synced();
            if (!synced && !was_synced_logged) {
                ESP_LOGI(TAG, "waiting for SNTP before HTTPS");
                was_synced_logged = true;
            }

            /* A single failed TLS handshake used to hide the weather slide for
             * the whole poll interval (10 min). Retry quickly until it lands. */
            if (synced && (next_wx == 0 || now >= next_wx)) {
                bool ok = weather_poll_forecast();
                next_wx = esp_timer_get_time() +
                          (ok ? (int64_t)g_cfg.wx_poll_s : 30) * 1000000;
                if (!ok) {
                    ESP_LOGW(TAG, "forecast failed, retrying in 30 s");
                }
            }
            if (synced && (next_aqi == 0 || now >= next_aqi)) {
                bool ok = weather_poll_aqi();
                next_aqi = esp_timer_get_time() +
                           (ok ? (int64_t)g_cfg.aqi_poll_s : 60) * 1000000;
                if (!ok) {
                    ESP_LOGW(TAG, "aqi failed, retrying in 60 s");
                }
            }
            /* Quakes: fetched only by the apps (POST /quake), never here. */
            if (synced) {
                quake_tick();
                feeds_tick();
            }
        } else if (was_online) {
            if (offline_since == 0) {
                offline_since = now;
            } else if (now - offline_since > 30LL * 60 * 1000000 && !wifi_in_recovery()) {
                /* last resort; Wi-Fi retries on its own (wifi.c) and the
                 * setup hotspot must not be cut off while someone uses it */
                ESP_LOGW(TAG, "offline for 30 min, rebooting");
                evlog_add(EV_OFFLINE_REBOOT, 0);
                evlog_flush();
                esp_restart();
            }
        }

        /* Drop a stale "playing" flag if the phone stopped sending heartbeats. */
        app_state_t st;
        app_state_copy(&st);
        if (st.media.playing && strcmp(st.media.source, "APP") == 0 &&
            st.media.pos_ts_us > 0) {
            int64_t age = now - st.media.pos_ts_us;
            /* The phone reports a pause the moment it happens, so a missing
             * heartbeat usually means Wi-Fi or Android throttling, not a
             * pause: keep "playing" until the song should have ended
             * (+10 s), and at most 5 minutes. */
            int64_t pos_ms = (int64_t)st.media.position_ms + (int64_t)((age / 1000) * st.media.rate);
            bool past_end = st.media.duration_ms > 0 && pos_ms > (int64_t)st.media.duration_ms + 10000;
            bool too_long = age > 300LL * 1000000;
            if (age > (int64_t)g_cfg.app_presence_timeout_s * 1000000 &&
                (past_end || too_long || st.media.duration_ms == 0)) {
                media_info_t m = st.media;
                m.playing = false;
                app_state_set_media(&m);
                ESP_LOGI(TAG, "media heartbeat stale, marking paused");
            }
        }

        /* Last.fm fallback when the phone has gone quiet. It self-throttles
         * to one poll every 30 s and is a no-op without an API key. HTTPS
         * needs a valid clock for certificate verification. */
        if (time_is_synced()) {
            lastfm_poll();
        }

        evlog_tick();
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "Desk Clock booting");
    ESP_LOGI(TAG, "heap %u, largest %u",
             (unsigned)esp_get_free_heap_size(),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));

    config_init();
    diag_init();
    evlog_init();
    evlog_add(EV_BOOT, esp_reset_reason());
    feeds_init();
    app_state_init();
    quake_init();
    lastfm_init();

    /* lwIP sockets (HTTP server, TLS fetch) need the netif and the default
     * event loop before anything calls socket(). wifi_start() assumes both
     * already exist. */
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    backlight_init();          /* dark until the first frame */
    display_init();
    art_init();
    wallpaper_init();
    ui_init();

    http_server_start();

    led_init();
    led_start_task();

    touch_init();
    touch_start_task();

    wifi_start();
    hangwd_start();

    /* Weather/USGS JSON parsing + TLS needs more than 8 KB: the cJSON tree
     * overflowed this stack in QEMU at the first forecast poll. */
    /* 16 KB: trimming to 13 KB overflowed on an immediate weather+AQI refetch after
     * a city change (caught in QEMU, 2026-11-28). Do not trim without a soak. */
    xTaskCreatePinnedToCore(net_task, "net", 16384, NULL, 5, NULL, 0);

    ESP_LOGI(TAG, "boot complete, heap %u largest %u",
             (unsigned)esp_get_free_heap_size(),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
}
