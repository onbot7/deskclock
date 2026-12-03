#include "usgs.h"
#include "ipe.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "cJSON.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "app_state.h"
#include "config.h"
#include "time_sync.h"
#include "wifi.h"

static const char *TAG = "quake";

/* The clock does no quake fetching of its own (2026-11-29): the Android and
 * Linux apps fetch USGS and EMSC and push them with POST /quake, which keeps
 * TLS clients and their RAM off the ESP32. The same quake arrives from both
 * agencies with different ids, so candidates are merged by time+epicentre
 * before anything is shown. With no app running, the last quake simply ages
 * out of the rotation. */

#define QMAX 12     /* best-of list; apps push <= 25 events and one is shown */
#define SLIDE_MIN_MAG 4.0f

enum { SRC_USGS, SRC_EMSC, SRC_COUNT };
static const char *const k_src[SRC_COUNT] = { "usgs", "emsc" };

typedef struct {
    quake_info_t q;
    int src;
} cand_t;

static cand_t s_cand[QMAX];
static int s_ncand;

/* Push task and net task both publish; this guards the alert dedupe state and
 * serialises the "never regress to an older event" check with app_state. */
static SemaphoreHandle_t s_quake_mutex;

/* Last event we raised the alert for, so the same quake reported by several
 * agencies (or re-reported with a corrected magnitude) alerts only once. */
static int64_t s_alert_t;
static double s_alert_lat, s_alert_lon;

void quake_init(void)
{
    if (!s_quake_mutex) {
        s_quake_mutex = xSemaphoreCreateMutex();
    }
}

double geo_distance_km(double lat1, double lon1, double lat2, double lon2)
{
    const double R = 6371.0;
    const double d2r = M_PI / 180.0;
    double dlat = (lat2 - lat1) * d2r;
    double dlon = (lon2 - lon1) * d2r;
    double a = sin(dlat / 2) * sin(dlat / 2) +
               cos(lat1 * d2r) * cos(lat2 * d2r) *
               sin(dlon / 2) * sin(dlon / 2);
    return 2.0 * R * atan2(sqrt(a), sqrt(1.0 - a));
}


static bool same_event(const quake_info_t *a, const quake_info_t *b)
{
    int64_t dt = a->time_epoch - b->time_epoch;
    if (dt < 0) {
        dt = -dt;
    }
    return dt <= 120 &&
           geo_distance_km(a->lat, a->lon, b->lat, b->lon) <= 200.0;
}

/* Fill everything derived from the raw catalogue fields. */
static bool make_quake(quake_info_t *q, const char *id, const char *place,
                       double lat, double lon, double depth, float mag,
                       int64_t t, int64_t now)
{
    if (t == 0 || mag < SLIDE_MIN_MAG) {
        return false;
    }
    int64_t age = now - t;
    if (age < 0) {
        age = 0;
    }
    if (age > 7 * 86400) {
        return false;
    }

    double epi = geo_distance_km(g_cfg.home_lat, g_cfg.home_lon, lat, lon);
    int mmi = ipe_mmi(mag, epi);   /* shaking expected here (feeds/ipe.c) */

    memset(q, 0, sizeof(*q));
    snprintf(q->id, sizeof(q->id), "%s", id ? id : "");
    q->mag = mag;
    snprintf(q->place, sizeof(q->place), "%s", place ? place : "");
    q->distance_km = (int)(epi + 0.5);
    q->depth_km = (float)depth;
    q->est_mmi = mmi;
    q->mmi = 0;
    q->age_s = age;
    q->time_epoch = t;
    q->lat = (float)lat;
    q->lon = (float)lon;
    q->valid = true;

    bool near = (mag >= g_cfg.quake_interrupt_min_mag_x10 / 10.0f) &&
                (epi <= g_cfg.quake_interrupt_radius_km);
    bool global = mag >= 6.0f;
    bool shaking = mmi >= 5;
    q->interrupt = (age <= (int64_t)g_cfg.quake_interrupt_age_min * 60) &&
                   (near || global || shaking);
    return true;
}

/* Merge duplicates; when two agencies disagree, the higher magnitude wins and
 * keeps the id/place of the first source that reported it. */
static void add_candidate(quake_info_t *q, int src)
{
    for (int i = 0; i < s_ncand; i++) {
        if (same_event(&s_cand[i].q, q)) {
            if (q->mag > s_cand[i].q.mag) {
                s_cand[i].q = *q;
                s_cand[i].src = src;
            }
            return;
        }
    }
    if (s_ncand < QMAX) {
        s_cand[s_ncand].q = *q;
        s_cand[s_ncand].src = src;
        s_ncand++;
        return;
    }

    /* Full: each feed is ordered oldest-first, so without this the freshest
     * events -- the whole reason for merging catalogues -- would be the ones
     * dropped. Evict the oldest candidate instead. */
    int oldest = 0;
    for (int i = 1; i < s_ncand; i++) {
        if (s_cand[i].q.time_epoch < s_cand[oldest].q.time_epoch) {
            oldest = i;
        }
    }
    if (q->time_epoch > s_cand[oldest].q.time_epoch) {
        s_cand[oldest].q = *q;
        s_cand[oldest].src = src;
    }
}

/* ---- publishing -------------------------------------------------------- */

/* The last shown quake survives a reboot or a flash: the apps push only every
 * 5 minutes, and the clock no longer fetches on its own. Written only when
 * the event changes (a few times a day). */
static char s_saved_id[sizeof(((quake_info_t *)0)->id)];
static bool s_restored;

static void save_last(const quake_info_t *q)
{
    if (strcmp(q->id, s_saved_id) == 0) {
        return;
    }
    nvs_handle_t h;
    if (nvs_open("quake", NVS_READWRITE, &h) == ESP_OK) {
        if (nvs_set_blob(h, "last", q, sizeof(*q)) == ESP_OK && nvs_commit(h) == ESP_OK) {
            snprintf(s_saved_id, sizeof(s_saved_id), "%s", q->id);
        }
        nvs_close(h);
    }
}

void quake_tick(void)
{
    int64_t now = time_epoch();
    if (now < 1700000000) {
        return;
    }
    if (!s_restored) {
        s_restored = true;
        quake_info_t q;
        size_t len = sizeof(q);
        nvs_handle_t h;
        bool ok = false;
        if (nvs_open("quake", NVS_READONLY, &h) == ESP_OK) {
            ok = nvs_get_blob(h, "last", &q, &len) == ESP_OK && len == sizeof(q);
            nvs_close(h);
        }
        app_state_t *st = app_state_lock();
        bool have = st->quake.valid;
        app_state_unlock();
        if (ok && q.valid && !have && now - q.time_epoch <= 86400) {
            q.interrupt = false;            /* never re-alarm after a reboot */
            q.age_s = now - q.time_epoch;
            snprintf(s_saved_id, sizeof(s_saved_id), "%s", q.id);
            app_state_set_quake(&q);
            ESP_LOGI(TAG, "restored M%.1f %s", q.mag, q.place);
        }
    }
    /* age_s used to be set only when a push arrived, so without pushes the
     * slide said "7 min ago" forever and never aged out of the rotation */
    app_state_t *st = app_state_lock();
    if (st->quake.valid && st->quake.time_epoch > 0) {
        st->quake.age_s = now - st->quake.time_epoch;
    }
    app_state_unlock();
}

/* Called with s_quake_mutex held. A push can arrive while the 5-minute poll
 * is still returning an older catalogue, so never walk the slide backwards. */
static void publish_locked(const quake_info_t *q)
{
    app_state_t *st = app_state_lock();
    bool regress = st->quake.valid && st->quake.time_epoch > q->time_epoch;
    app_state_unlock();
    if (!regress) {
        app_state_set_quake(q);
        save_last(q);
    }

    if (!q->interrupt) {
        return;
    }
    int64_t dt = q->time_epoch - s_alert_t;
    if (dt < 0) {
        dt = -dt;
    }
    bool dup = dt <= 120 &&
               geo_distance_km(q->lat, q->lon, s_alert_lat, s_alert_lon) <= 200.0;
    if (!dup) {
        s_alert_t = q->time_epoch;
        s_alert_lat = q->lat;
        s_alert_lon = q->lon;
        /* no distance in the log: with the quake's place it gives away home */
        ESP_LOGW(TAG, "INTERRUPT M%.1f %s (est MMI %d)", q->mag, q->place, q->est_mmi);
        app_state_raise_alert(g_cfg.quake_interrupt_hold_s);
    }
}

static bool publish_best(int64_t now, const char *why);
static volatile int64_t s_app_push_us;     /* last quake list pushed by an app */

/* POST /quake from the apps:
 *   {"src":"usgs","events":[{"id","place","lat","lon","depth_km","mag","time"}]}
 * time = epoch seconds. Same merge / pick / alert path as the poll. */
bool quake_ingest_app(const char *json, int len)
{
    int64_t now = time_epoch();
    if (now < 1700000000) {
        return false;
    }
    cJSON *root = cJSON_ParseWithLength(json, (size_t)len);
    if (!root) {
        return false;
    }
    const cJSON *src = cJSON_GetObjectItem(root, "src");
    int sidx = (cJSON_IsString(src) && strcmp(src->valuestring, "emsc") == 0) ? SRC_EMSC : SRC_USGS;
    const cJSON *ev = cJSON_GetObjectItem(root, "events");
    xSemaphoreTake(s_quake_mutex, portMAX_DELAY);
    s_ncand = 0;
    const cJSON *e;
    cJSON_ArrayForEach(e, ev) {
        const cJSON *mag = cJSON_GetObjectItem(e, "mag"), *t = cJSON_GetObjectItem(e, "time");
        const cJSON *la = cJSON_GetObjectItem(e, "lat"), *lo = cJSON_GetObjectItem(e, "lon");
        if (!cJSON_IsNumber(mag) || !cJSON_IsNumber(t) || !cJSON_IsNumber(la) || !cJSON_IsNumber(lo)) continue;
        const cJSON *id = cJSON_GetObjectItem(e, "id"), *pl = cJSON_GetObjectItem(e, "place");
        const cJSON *dp = cJSON_GetObjectItem(e, "depth_km");
        quake_info_t q;
        if (make_quake(&q, cJSON_IsString(id) ? id->valuestring : "",
                       cJSON_IsString(pl) ? pl->valuestring : "",
                       la->valuedouble, lo->valuedouble,
                       cJSON_IsNumber(dp) ? dp->valuedouble : 10.0,
                       (float)mag->valuedouble, (int64_t)t->valuedouble, now)) {
            snprintf(q.src, sizeof(q.src), "%s", k_src[sidx]);
            /* USGS's own intensity for the event (ShakeMap max), when known */
            const cJSON *mm = cJSON_GetObjectItem(e, "mmi");
            if (cJSON_IsNumber(mm) && mm->valuedouble >= 1 && mm->valuedouble <= 12) {
                q.mmi = (int)(mm->valuedouble + 0.5);
            }
            add_candidate(&q, sidx);
        }
    }
    xSemaphoreGive(s_quake_mutex);
    cJSON_Delete(root);
    s_app_push_us = esp_timer_get_time();
    return publish_best(now, "app push");
}

static bool publish_best(int64_t now, const char *why)
{
    /* Most recent M4+ wins the slide; the strongest interruptible event wins
     * the alert. */
    int slide = -1;
    int intr = -1;
    for (int i = 0; i < s_ncand; i++) {
        const quake_info_t *q = &s_cand[i].q;
        if (slide < 0 || q->time_epoch > s_cand[slide].q.time_epoch ||
            (q->time_epoch == s_cand[slide].q.time_epoch &&
             q->mag > s_cand[slide].q.mag)) {
            slide = i;
        }
        if (q->interrupt && (intr < 0 || q->mag > s_cand[intr].q.mag)) {
            intr = i;
        }
    }

    xSemaphoreTake(s_quake_mutex, portMAX_DELAY);
    quake_info_t q;
    if (intr >= 0) {
        q = s_cand[intr].q;
        q.interrupt = true;
    } else if (slide >= 0) {
        q = s_cand[slide].q;
        q.interrupt = false;
    } else {
        app_state_t *st = app_state_lock();
        bool fresh = st->quake.valid &&
                     (now - st->quake.time_epoch) < 30 * 60;
        app_state_unlock();
        if (!fresh) {
            memset(&q, 0, sizeof(q));
            q.valid = false;
            app_state_set_quake(&q);
            ESP_LOGI(TAG, "no M%.0f+ in 24 h from any source", (double)SLIDE_MIN_MAG);
        }
        xSemaphoreGive(s_quake_mutex);
        return true;
    }

    publish_locked(&q);
    xSemaphoreGive(s_quake_mutex);

    if (!q.interrupt) {
        ESP_LOGI(TAG, "%s: %d events, newest M%.1f %s", why, s_ncand, q.mag, q.place);
    }
    return true;
}
