#include "app_state.h"

#include <string.h>
#include <time.h>
#include <stdio.h>
#include "esp_timer.h"
#include "esp_log.h"

static const char *TAG = "state";

static app_state_t s_state;
static SemaphoreHandle_t s_lock;

static const char *const k_slide_names[SLIDE_COUNT + 1] = {
    [0]  = "None",
    [1]  = "Clock",
    [2]  = "Weather",
    [3]  = "Now playing",
    [4]  = "Last quake",
    [5]  = "System",
    [6]  = "Focus",
    [7]  = "Notifications",
    [8]  = "PC",
    [9]  = "Card 1",
    [10] = "Card 2",
    [11] = "Card 3",
    [12] = "Card 4",
};

const char *slide_name_for(int id)
{
    if (id < 0 || id > SLIDE_COUNT) {
        return "?";
    }
    return k_slide_names[id];
}

void app_state_init(void)
{
    memset(&s_state, 0, sizeof(s_state));
    s_state.net = NET_OFFLINE;
    s_state.mode = APP_BOOT;
    snprintf(s_state.state, sizeof(s_state.state), "BOOT");
    s_state.slide = 1;
    snprintf(s_state.slide_name, sizeof(s_state.slide_name), "%s", slide_name_for(1));
    s_state.boot_us = esp_timer_get_time();
    s_lock = xSemaphoreCreateMutex();
    configASSERT(s_lock);
}

app_state_t *app_state_lock(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    return &s_state;
}

void app_state_unlock(void)
{
    xSemaphoreGive(s_lock);
}

void app_state_copy(app_state_t *out)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *out = s_state;
    xSemaphoreGive(s_lock);
}

void app_state_set_net(net_state_t net)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_state.net = net;
    if (net == NET_ONLINE && s_state.mode != APP_INTERRUPT) {
        s_state.mode = APP_ONLINE;
        snprintf(s_state.state, sizeof(s_state.state), "ONLINE");
    } else if (net != NET_ONLINE && s_state.mode != APP_INTERRUPT) {
        s_state.mode = net == NET_CONNECTING ? APP_PROVISION : APP_STANDBY;
        snprintf(s_state.state, sizeof(s_state.state), net == NET_CONNECTING ? "CONNECTING" : "OFFLINE");
    }
    xSemaphoreGive(s_lock);
}

void app_state_set_mode(app_mode_t mode)
{
    static const char *const names[] = {
        [APP_BOOT] = "BOOT", [APP_PROVISION] = "PROVISION", [APP_ONLINE] = "ONLINE",
        [APP_INTERRUPT] = "INTERRUPT", [APP_STANDBY] = "STANDBY",
    };
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_state.mode = mode;
    snprintf(s_state.state, sizeof(s_state.state), "%s", names[mode]);
    xSemaphoreGive(s_lock);
}

void app_state_set_media(const media_info_t *m)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_state.media = *m;
    s_state.media.pos_ts_us = esp_timer_get_time();
    xSemaphoreGive(s_lock);
}

void app_state_set_weather(const weather_info_t *w)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_state.weather = *w;
    s_state.weather.updated_us = esp_timer_get_time();
    xSemaphoreGive(s_lock);
}

void app_state_set_quake(const quake_info_t *q)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_state.quake = *q;
    s_state.quake.updated_us = esp_timer_get_time();
    if (q->interrupt) {
        s_state.mode = APP_INTERRUPT;
        snprintf(s_state.state, sizeof(s_state.state), "INTERRUPT");
    }
    xSemaphoreGive(s_lock);
}

void app_state_set_slide(int slide, const char *name)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_state.slide = slide;
    snprintf(s_state.slide_name, sizeof(s_state.slide_name), "%s",
             name ? name : slide_name_for(slide));
    xSemaphoreGive(s_lock);
}

void app_state_pin_slide(int slide, int seconds)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    /* slide 0 or seconds 0 means "resume rotation", never a permanent pin.
     * A stuck pin used to freeze the panel on one slide until reboot. */
    if (slide <= 0 || seconds <= 0) {
        s_state.slide_pin = 0;
        s_state.pin_until_us = 0;
    } else {
        s_state.slide_pin = slide;
        s_state.pin_until_us = esp_timer_get_time() + (int64_t)seconds * 1000000;
    }
    xSemaphoreGive(s_lock);
}

void app_state_set_art_id(const char *art_id)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    snprintf(s_state.art_id, sizeof(s_state.art_id), "%s", art_id ? art_id : "");
    snprintf(s_state.media.art_id, sizeof(s_state.media.art_id), "%s", art_id ? art_id : "");
    xSemaphoreGive(s_lock);
}

const notify_info_t *app_state_notify_at(const app_state_t *st, int i)
{
    if (i < 0 || i >= st->notify_count) {
        return NULL;
    }
    return &st->notify[(st->notify_total - 1 - (uint32_t)i) % NOTIFY_SLOTS];
}

void app_state_note_notify(const char *app, const char *title, const char *text, int64_t ts)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    notify_info_t *slot = &s_state.notify[s_state.notify_total % NOTIFY_SLOTS];
    s_state.notify_total++;
    snprintf(slot->app, sizeof(slot->app), "%s", app ? app : "");
    snprintf(slot->title, sizeof(slot->title), "%s", title ? title : "");
    snprintf(slot->text, sizeof(slot->text), "%s", text ? text : "");
    slot->ts = ts;
    if (s_state.notify_count < NOTIFY_SLOTS) {
        s_state.notify_count++;
    }
    s_state.last_notify_ts = (int64_t)time(NULL);   /* /status: epoch s, like last_art_ts */
    xSemaphoreGive(s_lock);
}

void app_state_raise_alert(int hold_s)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_state.alert.active = true;
    s_state.alert.until_us = esp_timer_get_time() + (int64_t)hold_s * 1000000;
    s_state.mode = APP_INTERRUPT;
    snprintf(s_state.state, sizeof(s_state.state), "INTERRUPT");
    xSemaphoreGive(s_lock);
}

void app_state_dismiss_alert(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_state.alert.active = false;
    s_state.alert.until_us = 0;
    s_state.quake.interrupt = false;
    if (s_state.mode == APP_INTERRUPT) {
        s_state.mode = s_state.net == NET_ONLINE ? APP_ONLINE : APP_STANDBY;
        snprintf(s_state.state, sizeof(s_state.state), "%s",
                 s_state.net == NET_ONLINE ? "ONLINE" : "OFFLINE");
    }
    xSemaphoreGive(s_lock);
}
