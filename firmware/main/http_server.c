#include "http_server.h"

#include <stdio.h>
#include "util/recv.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "esp_heap_caps.h"
#include "esp_app_desc.h"
#include "cJSON.h"
#include "mbedtls/sha256.h"
#include "app_state.h"
#include "art.h"
#include "config.h"
#include "led.h"
#include "time_sync.h"
#include "version.h"
#include "wallpaper.h"
#include "display.h"
#include "diag.h"
#include "ui.h"
#include "feeds_store.h"
#include "esp_core_dump.h"
#include "esp_ota_ops.h"
#include "hangwd.h"
#include "evlog.h"
#include "membudget.h"
#include "esp_partition.h"
#include "wifi.h"
#include "weather.h"
#include "ui/ui.h"
#include "touch.h"
#include "usgs.h"

/* A dump only appears after a crash, which reboots, so check it once per
 * boot: the check CRCs ~43 KB of flash and /status is polled every 4 s. */
static int8_t s_dump = -1;

static bool coredump_present(void)
{
    if (s_dump < 0) {
        s_dump = esp_core_dump_image_check() == ESP_OK;
    }
    return s_dump;
}

static const char *TAG = "http";
static httpd_handle_t s_server;

#define JSON_MAX   4096

static bool ct_equal(const char *a, const char *b)
{
    size_t la = strlen(a), lb = strlen(b);
    if (la != lb) {
        return false;
    }
    unsigned char d = 0;
    for (size_t i = 0; i < la; i++) {
        d |= (unsigned char)(a[i] ^ b[i]);
    }
    return d == 0;
}

/* Token rotation is two-phase: the previous token keeps working until the
 * new one is first used (at most 60 s), so a rotate reply lost on the
 * way to the phone doesn't lock out every phone. A rotate retried with the
 * old token gets the same new token back. The HTTP server runs one task, so
 * plain statics are enough. */
static char s_old_token[sizeof(g_cfg.api_token)];
static int64_t s_old_until;
static bool s_via_old;

static bool authorised(httpd_req_t *req)
{
    char tok[64];
    s_via_old = false;
    if (httpd_req_get_hdr_value_str(req, "X-Auth-Token", tok, sizeof(tok)) != ESP_OK) {
        return false;
    }
    bool ok = ct_equal(tok, g_cfg.api_token);
    if (ok) {
        s_old_token[0] = '\0';           /* the new token is in use: the old one is gone */
    } else if (s_old_token[0] && esp_timer_get_time() < s_old_until && ct_equal(tok, s_old_token)) {
        ok = s_via_old = true;
    }
    if (ok && !g_cfg.paired) {
        g_cfg.paired = true;              /* a phone has the token: hide the pairing code */
        config_save();
        ui_show_pairing(false);
    }
    return ok;
}

static esp_err_t deny(httpd_req_t *req)
{
    httpd_resp_set_status(req, "401 Unauthorized");
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"error\":\"unauthorised\"}");
}

static esp_err_t send_json(httpd_req_t *req, const char *status, cJSON *root)
{
    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!out) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t err = httpd_resp_sendstr(req, out);
    free(out);
    return err;
}

static esp_err_t send_error(httpd_req_t *req, const char *status, const char *msg)
{
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "error", msg);
    return send_json(req, status, root);
}

/* Uploads wait while an HTTPS fetch runs or when they would leave less than
 * Wi-Fi needs (membudget.c): answer 503 and let the app retry. */
static bool low_memory(httpd_req_t *req, size_t need)
{
    (void)req;
    return membudget_upload_refused(need);
}

static esp_err_t send_busy(httpd_req_t *req)
{
    return send_error(req, "503 Service Unavailable", "low memory, retry shortly");
}

static char *read_body(httpd_req_t *req, size_t max)
{
    if (req->content_len == 0 || req->content_len >= max) {
        return NULL;
    }
    char *buf = malloc(req->content_len + 1);
    if (!buf) {
        return NULL;
    }
    size_t got = 0;
    while (got < req->content_len) {
        int r = recv_bounded(req, buf + got, req->content_len - got);
        if (r <= 0) {
            free(buf);
            return NULL;
        }
        got += (size_t)r;
    }
    buf[got] = '\0';
    return buf;
}

/* ---- handlers ------------------------------------------------------------ */

static esp_err_t timed_handler(httpd_req_t *req)
{
    esp_err_t (*h)(httpd_req_t *) = (esp_err_t (*)(httpd_req_t *))req->user_ctx;
    hangwd_http_enter();
    esp_err_t r = h(req);
    hangwd_http_exit();
    return r;
}

/* Cheap liveness probe; also tells the phone whether to send lyric lines
 * (polled every few seconds instead of the big /status). */
static esp_err_t h_health(httpd_req_t *req)
{
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, ui_lyrics_view() ? "{\"ok\":true,\"lyrics_view\":true}"
                                                    : "{\"ok\":true,\"lyrics_view\":false}");
}

static cJSON *media_json(const app_state_t *st)
{
    const media_info_t *m = &st->media;
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "source", m->source);
    cJSON_AddBoolToObject(o, "playing", m->playing);
    cJSON_AddStringToObject(o, "title", m->title);
    cJSON_AddStringToObject(o, "artist", m->artist);
    cJSON_AddStringToObject(o, "album", m->album);
    cJSON_AddNumberToObject(o, "duration_ms", m->duration_ms);

    uint32_t pos = m->position_ms;
    if (m->playing && m->pos_ts_us > 0) {
        int64_t dt_us = esp_timer_get_time() - m->pos_ts_us;
        if (dt_us > 0) {
            pos += (uint32_t)((dt_us / 1000) * m->rate);
        }
        if (m->duration_ms > 0 && pos > m->duration_ms) {
            pos = m->duration_ms;
        }
    }
    cJSON_AddNumberToObject(o, "position_ms", pos);
    cJSON_AddNumberToObject(o, "rate", m->rate);
    cJSON_AddBoolToObject(o, "loved", m->loved);
    if (m->has_plays) {
        cJSON_AddNumberToObject(o, "plays", m->plays);
    } else {
        cJSON_AddNullToObject(o, "plays");
    }
    cJSON_AddStringToObject(o, "art_id", m->art_id);
    return o;
}

static cJSON *weather_json(const weather_info_t *w)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "temp_c", w->temp_c);
    cJSON_AddNumberToObject(o, "feels_c", w->feels_c);
    cJSON_AddNumberToObject(o, "humidity", w->humidity);
    cJSON_AddNumberToObject(o, "wind_kmh", w->wind_kmh);
    cJSON_AddNumberToObject(o, "pressure_hpa", w->pressure_hpa);
    cJSON_AddNumberToObject(o, "code", w->code);
    cJSON_AddNumberToObject(o, "is_day", w->is_day);
    cJSON_AddNumberToObject(o, "uv", w->uv);
    if (w->has_aqi) {
        cJSON_AddNumberToObject(o, "aqi", w->aqi);
    } else {
        cJSON_AddNullToObject(o, "aqi");
    }
    cJSON_AddStringToObject(o, "aqi_band", w->aqi_band);
    cJSON_AddStringToObject(o, "sunrise", w->sunrise);
    cJSON_AddStringToObject(o, "sunset", w->sunset);
    /* for the apps' weather pages (mirror the clock slide) */
    cJSON_AddStringToObject(o, "condition", weather_condition_text(w->code));
    cJSON_AddNumberToObject(o, "tmax_c", w->tmax_c);
    cJSON_AddNumberToObject(o, "tmin_c", w->tmin_c);
    cJSON *hr = cJSON_AddArrayToObject(o, "hourly");
    for (int i = 0; i < 4; i++) {
        cJSON *h = cJSON_CreateObject();
        cJSON_AddNumberToObject(h, "hour", w->hourly[i].hour);
        cJSON_AddNumberToObject(h, "code", w->hourly[i].code);
        cJSON_AddNumberToObject(h, "temp_c", w->hourly[i].temp_c);
        cJSON_AddNumberToObject(h, "precip_pct", w->hourly[i].precip_pct);
        cJSON_AddItemToArray(hr, h);
    }
    return o;
}

static cJSON *quake_json(const quake_info_t *q)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "id", q->id);
    cJSON_AddNumberToObject(o, "mag", q->mag);
    cJSON_AddStringToObject(o, "place", q->place);
    cJSON_AddNumberToObject(o, "distance_km", q->distance_km);
    cJSON_AddNumberToObject(o, "depth_km", q->depth_km);
    cJSON_AddNumberToObject(o, "est_mmi", q->est_mmi);
    if (q->mmi > 0) {
        cJSON_AddNumberToObject(o, "mmi", q->mmi);
    } else {
        cJSON_AddNullToObject(o, "mmi");
    }
    cJSON_AddNumberToObject(o, "age_s", (double)q->age_s);
    cJSON_AddStringToObject(o, "src", q->src);
    cJSON_AddNumberToObject(o, "lat", (double)q->lat);
    cJSON_AddNumberToObject(o, "lon", (double)q->lon);
    return o;
}

static esp_err_t h_status(httpd_req_t *req)
{
    if (!authorised(req)) {
        return deny(req);
    }
    app_state_t st;
    app_state_copy(&st);

    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "fw", FW_VERSION);
    cJSON_AddNumberToObject(root, "utc_offset_s", g_cfg.utc_offset_s);
    {
        char lt[24];
        cJSON_AddStringToObject(root, "local_time", time_strftime(lt, sizeof(lt), "%Y-%m-%d %H:%M"));
    }
    {
        cJSON *rs = cJSON_AddObjectToObject(root, "reset");
        cJSON_AddStringToObject(rs, "reason", diag_reset_str());
        cJSON_AddNumberToObject(rs, "boots", diag_boots());
        cJSON_AddNumberToObject(rs, "crashes", diag_crashes());
        cJSON_AddNumberToObject(rs, "heap_min", (double)esp_get_minimum_free_heap_size());
        const hangwd_record_t *hg = hangwd_last();
        if (hg) {
            cJSON *h = cJSON_AddObjectToObject(rs, "hang");
            cJSON_AddStringToObject(h, "reason", hg->reason);
            cJSON_AddNumberToObject(h, "ui_age_ms", hg->ui_age_ms);
            cJSON_AddNumberToObject(h, "net_age_ms", hg->net_age_ms);
            cJSON_AddNumberToObject(h, "heap_free", hg->heap_free);
            cJSON_AddNumberToObject(h, "heap_min", hg->heap_min);
            cJSON_AddNumberToObject(h, "heap_largest", hg->heap_largest);
            cJSON_AddNumberToObject(h, "net_fail", hg->net_fail);
            cJSON_AddNumberToObject(h, "uptime_s", hg->uptime_s);
        }
#if CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH
        cJSON_AddBoolToObject(rs, "coredump", coredump_present());
#else
        cJSON_AddBoolToObject(rs, "coredump", false);
#endif
    }
    cJSON_AddNumberToObject(root, "uptime_s", (double)((esp_timer_get_time() - st.boot_us) / 1000000));
    cJSON_AddNumberToObject(root, "heap_free", esp_get_free_heap_size());
    cJSON_AddNumberToObject(root, "heap_largest",
                            heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    cJSON_AddNumberToObject(root, "api", 2);
    {
        extern uint32_t s_vis_fixes;
        cJSON_AddNumberToObject(root, "vis_fixes", s_vis_fixes);
        cJSON_AddBoolToObject(root, "recovery", wifi_in_recovery());
        cJSON_AddBoolToObject(root, "showcase", ui_showcase_active());
        cJSON *tp = cJSON_AddObjectToObject(root, "touch");
        cJSON_AddNumberToObject(tp, "raw", touch_raw());
        cJSON_AddNumberToObject(tp, "base", touch_baseline());
        cJSON_AddNumberToObject(tp, "taps", touch_taps());
    }
    {
        /* live accent (manual or wallpaper-derived): the app themes from it */
        char hex[8];
        snprintf(hex, sizeof(hex), "#%06X", (unsigned)(g_cfg.accent_rgb & 0xFFFFFF));
        cJSON_AddStringToObject(root, "accent", hex);
        cJSON_AddBoolToObject(root, "accent_auto", g_cfg.accent_auto);
    }
    cJSON_AddBoolToObject(root, "lyrics_view", ui_lyrics_view());   /* phone sends lyric lines */
    {
        pomo_t p;
        feeds_pomo_get(&p);
        cJSON_AddItemToObject(root, "pomodoro", pomo_to_json(&p, feeds_now_s()));
    }
    {
        display_gfx_t g;
        display_gfx_stats(&g);
        cJSON *gx = cJSON_AddObjectToObject(root, "gfx");
        cJSON_AddNumberToObject(gx, "frames", g.frames);
        cJSON_AddNumberToObject(gx, "render_ms", (double)(g.render_us / 1000));
        cJSON_AddNumberToObject(gx, "wait_ms", (double)(g.wait_us / 1000));
        cJSON_AddNumberToObject(gx, "max_ms", g.render_max_us / 1000);
    }
    cJSON *mem = cJSON_AddObjectToObject(root, "mem");
    cJSON_AddNumberToObject(mem, "internal_free", heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    cJSON_AddNumberToObject(mem, "internal_min", heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
    cJSON_AddNumberToObject(mem, "dma_free", heap_caps_get_free_size(MALLOC_CAP_DMA));
    cJSON_AddNumberToObject(mem, "dma_largest", heap_caps_get_largest_free_block(MALLOC_CAP_DMA));
    cJSON *hwm = cJSON_AddObjectToObject(mem, "stack_hwm");
    static const char *const tasks[] = { "net", "led", "art", "httpd", "taskLVGL", "main" };
    for (size_t i = 0; i < sizeof(tasks) / sizeof(tasks[0]); i++) {
        TaskHandle_t h = xTaskGetHandle(tasks[i]);
        if (h) {
            /* ESP-IDF reports the high-water mark in bytes (StackType_t is uint8_t) */
            cJSON_AddNumberToObject(hwm, tasks[i], uxTaskGetStackHighWaterMark(h));
        }
    }
    cJSON_AddNumberToObject(root, "rssi", wifi_rssi());
    cJSON_AddStringToObject(root, "ip", wifi_ip());
    cJSON_AddStringToObject(root, "ssid", wifi_ssid());
    cJSON_AddStringToObject(root, "state", st.state);
    cJSON_AddNumberToObject(root, "slide", st.slide);
    cJSON_AddStringToObject(root, "slide_name", st.slide_name);
    if (st.last_notify_ts > 0) {
        cJSON_AddNumberToObject(root, "last_notify_ts", (double)st.last_notify_ts);
    } else {
        cJSON_AddNullToObject(root, "last_notify_ts");
    }
    if (st.last_art_ts > 0) {
        cJSON_AddNumberToObject(root, "last_art_ts", (double)st.last_art_ts);
    } else {
        cJSON_AddNullToObject(root, "last_art_ts");
    }

    cJSON_AddBoolToObject(root, "quiet", config_quiet_now());
    {
        /* the song map the phone sent for this track (LED "song" effect),
         * the tempo in use (tap tempo or the map's) and the sync offset */
        int nsec, nlines;
        float bpm;
        int32_t offset;
        cJSON *song = cJSON_AddObjectToObject(root, "song");
        cJSON_AddBoolToObject(song, "map", feeds_song_info(&nsec, &nlines, &bpm, &offset));
        cJSON_AddNumberToObject(song, "sections", nsec);
        cJSON_AddNumberToObject(song, "lines", nlines);
        cJSON_AddNumberToObject(song, "bpm", bpm);
        cJSON_AddNumberToObject(song, "offset_ms", offset);
    }

    if (st.media.title[0] || st.media.playing) {
        cJSON_AddItemToObject(root, "media", media_json(&st));
    } else {
        cJSON_AddNullToObject(root, "media");
    }
    if (st.weather.valid) {
        cJSON_AddItemToObject(root, "weather", weather_json(&st.weather));
    } else {
        cJSON_AddNullToObject(root, "weather");
    }
    if (st.quake.valid) {
        cJSON_AddItemToObject(root, "quake", quake_json(&st.quake));
    } else {
        cJSON_AddNullToObject(root, "quake");
    }

    return send_json(req, "200 OK", root);
}

static esp_err_t h_config_get(httpd_req_t *req)
{
    if (!authorised(req)) {
        return deny(req);
    }
    cJSON *root = cJSON_CreateObject();
    config_to_json(root);
    return send_json(req, "200 OK", root);
}

static esp_err_t h_config_post(httpd_req_t *req)
{
    if (!authorised(req)) {
        return deny(req);
    }
    char *body = read_body(req, JSON_MAX);
    if (!body) {
        return send_error(req, "400 Bad Request", "body too large or missing");
    }
    cJSON *root = cJSON_Parse(body);
    free(body);
    if (!root || !cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return send_error(req, "400 Bad Request", "invalid json");
    }
    char err[96] = "";
    bool ok = config_apply_json(root, err, sizeof(err));
    /* a saved LED choice ends the colour-picker preview at once */
    if (ok && (cJSON_GetObjectItem(root, "led_mode") || cJSON_GetObjectItem(root, "led_palette") ||
               cJSON_GetObjectItem(root, "led_color"))) {
        led_preview_cancel();
    }
    cJSON_Delete(root);
    if (!ok) {
        return send_error(req, "400 Bad Request", err);
    }
    cJSON *out = cJSON_CreateObject();
    cJSON_AddBoolToObject(out, "ok", true);
    config_to_json(out);
    return send_json(req, "200 OK", out);
}

static esp_err_t h_notify(httpd_req_t *req)
{
    if (!authorised(req)) {
        return deny(req);
    }
    char *body = read_body(req, JSON_MAX);
    if (!body) {
        return send_error(req, "400 Bad Request", "body missing");
    }
    cJSON *root = cJSON_Parse(body);
    free(body);
    if (!root) {
        return send_error(req, "400 Bad Request", "invalid json");
    }
    const cJSON *app = cJSON_GetObjectItem(root, "app");
    const cJSON *title = cJSON_GetObjectItem(root, "title");
    const cJSON *text = cJSON_GetObjectItem(root, "text");
    /* Stored on the clock's own monotonic timeline (us since boot): the UI
     * ages notifications against esp_timer_get_time(). The phone's "ts" was
     * epoch ms, so the old comparison never matched and the slide never
     * rotated in. */
    int64_t when = esp_timer_get_time();
    app_state_note_notify(cJSON_IsString(app) ? app->valuestring : "",
                          cJSON_IsString(title) ? title->valuestring : "",
                          cJSON_IsString(text) ? text->valuestring : "",
                          when);
    cJSON_Delete(root);
    ESP_LOGI(TAG, "notify received");
    httpd_resp_set_status(req, "202 Accepted");
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

static void copy_str(char *dst, size_t len, const cJSON *o)
{
    snprintf(dst, len, "%s", cJSON_IsString(o) ? o->valuestring : "");
}

static esp_err_t h_media(httpd_req_t *req)
{
    if (!authorised(req)) {
        return deny(req);
    }
    char *body = read_body(req, JSON_MAX);
    if (!body) {
        return send_error(req, "400 Bad Request", "body missing");
    }
    cJSON *root = cJSON_Parse(body);
    free(body);
    if (!root) {
        return send_error(req, "400 Bad Request", "invalid json");
    }

    media_info_t m;
    memset(&m, 0, sizeof(m));
    copy_str(m.source, sizeof(m.source), cJSON_GetObjectItem(root, "source"));
    if (m.source[0] == '\0') {
        snprintf(m.source, sizeof(m.source), "APP");
    }
    const cJSON *j;
    if ((j = cJSON_GetObjectItem(root, "playing"))) {
        m.playing = cJSON_IsTrue(j);
    }
    copy_str(m.title, sizeof(m.title), cJSON_GetObjectItem(root, "title"));
    copy_str(m.artist, sizeof(m.artist), cJSON_GetObjectItem(root, "artist"));
    {
        /* a new track invalidates the phone-drawn title/artist/lyric lines */
        app_state_t *cur = app_state_lock();
        bool changed = strcmp(cur->media.title, m.title) != 0 || strcmp(cur->media.artist, m.artist) != 0;
        app_state_unlock();
        if (changed) {
            feeds_text_clear_all();
            feeds_song_clear();
        }
    }
    copy_str(m.album, sizeof(m.album), cJSON_GetObjectItem(root, "album"));
    if ((j = cJSON_GetObjectItem(root, "duration_ms"))) {
        m.duration_ms = (uint32_t)j->valuedouble;
    }
    if ((j = cJSON_GetObjectItem(root, "position_ms"))) {
        m.position_ms = (uint32_t)j->valuedouble;
    }
    if ((j = cJSON_GetObjectItem(root, "rate"))) {
        m.rate = (float)j->valuedouble;
    } else {
        m.rate = 1.0f;
    }
    if ((j = cJSON_GetObjectItem(root, "loved"))) {
        m.loved = cJSON_IsTrue(j);
    }
    if ((j = cJSON_GetObjectItem(root, "plays")) && cJSON_IsNumber(j)) {
        m.plays = j->valueint;
        m.has_plays = true;
    }
    copy_str(m.art_id, sizeof(m.art_id), cJSON_GetObjectItem(root, "art_id"));

    app_state_set_media(&m);
    if (m.art_id[0]) {
        app_state_set_art_id(m.art_id);
    }
    cJSON_Delete(root);

    /* The phone must not trust its own memory of what it sent: the clock may
     * have rebooted, restored an older slot, or taken Last.fm art since. Ask
     * for the art whenever what we show differs from the track's art id. */
    bool need_art = m.art_id[0] && strcmp(m.art_id, art_id()) != 0 &&
                    strcmp(m.art_id, art_pending_id()) != 0;
    ESP_LOGI(TAG, "media %s %s - %s%s", m.playing ? "playing" : "paused", m.artist, m.title,
             need_art ? " (need art)" : "");
    httpd_resp_set_type(req, "application/json");
    char reply[64];
    snprintf(reply, sizeof(reply), "{\"ok\":true,\"need_art\":%s,\"lyrics_view\":%s}",
             need_art ? "true" : "false", ui_lyrics_view() ? "true" : "false");
    return httpd_resp_sendstr(req, reply);
}

static esp_err_t h_media_art(httpd_req_t *req)
{
    if (!authorised(req)) {
        return deny(req);
    }
    if (low_memory(req, 6 * 1024)) {
        return send_busy(req);
    }
    /* JPEG/PNG up to 64 KB, or raw "R565" (8 + 216*216*2 = 93,320 B) */
    if (req->content_len == 0 || req->content_len > 96 * 1024) {
        return send_error(req, "413 Payload Too Large", "art must be <= 96 KB");
    }

    char art_id[ART_ID_LEN] = "";
    httpd_req_get_hdr_value_str(req, "X-Art-Id", art_id, sizeof(art_id));
    /* Optional integrity check: lowercase hex SHA-256 of the body. A failed
     * check leaves the previous art untouched. A newer upload simply
     * supersedes an in-flight one (the art task only decodes the last file). */
    char want_sha[65] = "";
    httpd_req_get_hdr_value_str(req, "X-Art-Sha256", want_sha, sizeof(want_sha));
    mbedtls_sha256_context sha;
    mbedtls_sha256_init(&sha);
    mbedtls_sha256_starts(&sha, 0);

    FILE *f = fopen("/littlefs/art.tmp", "wb");
    if (!f) {
        return send_error(req, "500 Internal Server Error", "littlefs not mounted");
    }

    char *buf = malloc(4096);
    if (!buf) {
        fclose(f);
        return send_error(req, "500 Internal Server Error", "out of memory");
    }

    size_t got = 0;
    while (got < req->content_len) {
        size_t want = req->content_len - got;
        if (want > 4096) {
            want = 4096;
        }
        int r = recv_bounded(req, buf, want);
        if (r <= 0) {
            free(buf);
            fclose(f);
            remove("/littlefs/art.tmp");
            mbedtls_sha256_free(&sha);
            return send_error(req, "400 Bad Request", "short body");
        }
        mbedtls_sha256_update(&sha, (const unsigned char *)buf, (size_t)r);
        if (fwrite(buf, 1, (size_t)r, f) != (size_t)r) {
            free(buf);
            fclose(f);
            remove("/littlefs/art.tmp");
            mbedtls_sha256_free(&sha);
            return send_error(req, "500 Internal Server Error", "write failed");
        }
        got += (size_t)r;
    }
    free(buf);
    fclose(f);

    unsigned char digest[32];
    mbedtls_sha256_finish(&sha, digest);
    mbedtls_sha256_free(&sha);
    if (want_sha[0]) {
        char hex[65];
        for (int i = 0; i < 32; i++) {
            snprintf(&hex[i * 2], 3, "%02x", digest[i]);
        }
        if (strcasecmp(hex, want_sha) != 0) {
            remove("/littlefs/art.tmp");
            return send_error(req, "400 Bad Request", "sha256 mismatch");
        }
    }
    /* lfs rename replaces the destination atomically, so the old art.jpg is
     * never missing. It refuses while the art task still has art.jpg open
     * (decoding the previous upload): wait for it, up to ~3 s. */
    int tries = 0;
    while (rename("/littlefs/art.tmp", "/littlefs/art.jpg") != 0) {
        if (++tries > 30) {
            remove("/littlefs/art.tmp");
            return send_error(req, "503 Service Unavailable", "art decoder busy");
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }

    app_state_t *st = app_state_lock();
    st->last_art_ts = time_epoch();
    app_state_unlock();

    art_saved(art_id);
    ESP_LOGI(TAG, "art %u bytes id=%s", (unsigned)got, art_id);

    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

/* POST /wifi {"ssid","pass"}: new credentials (works on the recovery AP at
 * 192.168.4.1 too). The password is never echoed or logged. */
static esp_err_t h_wifi(httpd_req_t *req)
{
    if (!authorised(req)) {
        return deny(req);
    }
    char *body = read_body(req, JSON_MAX);
    if (!body) {
        return send_error(req, "400 Bad Request", "body missing");
    }
    cJSON *root = cJSON_Parse(body);
    free(body);
    const cJSON *ss = root ? cJSON_GetObjectItem(root, "ssid") : NULL;
    const cJSON *pw = root ? cJSON_GetObjectItem(root, "pass") : NULL;
    char err[48] = "";
    bool ok = cJSON_IsString(ss) &&
              wifi_set_credentials(ss->valuestring, cJSON_IsString(pw) ? pw->valuestring : "",
                                   err, sizeof(err));
    cJSON_Delete(root);
    if (!ok) {
        return send_error(req, "400 Bad Request", err[0] ? err : "ssid required");
    }
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

/* POST /quake {"src":"usgs|emsc","events":[...]} - USGS/EMSC fetched by the
 * apps; the clock never fetches quakes itself. */
static esp_err_t h_quake(httpd_req_t *req)
{
    if (!authorised(req)) {
        return deny(req);
    }
    if (req->content_len == 0 || req->content_len > 12 * 1024) {
        return send_error(req, "413 Payload Too Large", "quake list must be <= 12 KB");
    }
    char *body = read_body(req, 12 * 1024);
    if (!body) {
        return send_error(req, "400 Bad Request", "body missing");
    }
    bool ok = quake_ingest_app(body, (int)strlen(body));
    free(body);
    if (!ok) {
        return send_error(req, "400 Bad Request", "invalid quake list or clock not synced");
    }
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

static esp_err_t h_cmd(httpd_req_t *req)
{
    if (!authorised(req)) {
        return deny(req);
    }
    char *body = read_body(req, JSON_MAX);
    if (!body) {
        return send_error(req, "400 Bad Request", "body missing");
    }
    cJSON *root = cJSON_Parse(body);
    free(body);
    if (!root) {
        return send_error(req, "400 Bad Request", "invalid json");
    }

    const cJSON *j;
    if ((j = cJSON_GetObjectItem(root, "screen"))) {
        int screen = j->valueint;
        if (screen >= 0 && screen <= SLIDE_COUNT) {
            app_state_pin_slide(screen, screen > 0 ? 60 : 0);
            ESP_LOGI(TAG, "cmd screen=%d", screen);
        }
    }
    if ((j = cJSON_GetObjectItem(root, "showcase")) && cJSON_IsBool(j)) {
        ui_showcase(cJSON_IsTrue(j));
    }
    if ((j = cJSON_GetObjectItem(root, "test_recovery")) && cJSON_IsTrue(j)) {
        wifi_test_recovery(60);
    }
    /* OTA: reboot into the updater (factory slot), which takes the new
     * firmware over Wi-Fi with a progress bar (tools/ota.sh, the app). */
    if ((j = cJSON_GetObjectItem(root, "update")) && cJSON_IsTrue(j)) {
        const esp_partition_t *f =
            esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, NULL);
        if (!f || esp_ota_set_boot_partition(f) != ESP_OK) {
            cJSON_Delete(root);
            return send_error(req, "500 Internal Server Error", "no updater on this clock");
        }
        cJSON_Delete(root);
        ESP_LOGW(TAG, "rebooting into the updater");
        evlog_add(EV_REBOOT_CMD, 2);
        evlog_flush();
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"ok\":true,\"updater\":true}");
        vTaskDelay(pdMS_TO_TICKS(300));
        esp_restart();
    }
    /* new API token: the old one stops working at once; the reply carries
     * the new one so the app that asked can keep going */
    if ((j = cJSON_GetObjectItem(root, "rotate_token")) && cJSON_IsTrue(j)) {
        if (!s_via_old) {                 /* a retry with the old token: same new token */
            snprintf(s_old_token, sizeof(s_old_token), "%s", g_cfg.api_token);
            s_old_until = esp_timer_get_time() + 60LL * 1000000;
            config_new_token();
        }
        ESP_LOGW(TAG, "API token rotated");
        cJSON_Delete(root);
        cJSON *r = cJSON_CreateObject();
        cJSON_AddBoolToObject(r, "ok", true);
        cJSON_AddStringToObject(r, "token", g_cfg.api_token);
        return send_json(req, "200 OK", r);
    }
    /* colour picker, live: the ring shows the colour for ~10 s without
     * touching g_cfg (the app saves it with /config when the finger lifts) */
    if ((j = cJSON_GetObjectItem(root, "led_preview")) && cJSON_IsString(j) &&
        j->valuestring[0] == '#' && strlen(j->valuestring) == 7) {
        char *end = NULL;
        long rgb = strtol(j->valuestring + 1, &end, 16);
        if (end && !*end) {
            led_preview_color((int)rgb);
        }
    }
    /* LED settings back to the first-boot defaults; also ends a preview,
     * an effect override and a PixelForge image */
    if ((j = cJSON_GetObjectItem(root, "led_reset")) && cJSON_IsTrue(j)) {
        config_led_defaults(&g_cfg);
        led_preview_cancel();
        led_override(NULL);
        led_set_pixels(NULL, 0);
        config_save();
        ESP_LOGI(TAG, "LED settings reset");
    }
    /* the pairing screen on the clock itself (already-paired phones and
     * screenshots); the token stays on the clock's screen */
    if ((j = cJSON_GetObjectItem(root, "pair_screen")) && cJSON_IsBool(j)) {
        ui_show_pairing(cJSON_IsTrue(j));
    }
    if ((j = cJSON_GetObjectItem(root, "preview_boot")) && cJSON_IsTrue(j)) {
        ui_request_boot_preview();
    }
#if CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH
    if ((j = cJSON_GetObjectItem(root, "coredump_erase")) && cJSON_IsTrue(j)) {
        esp_core_dump_image_erase();
        s_dump = 0;
    }
#endif
    if ((j = cJSON_GetObjectItem(root, "dismiss")) && cJSON_IsTrue(j)) {
        app_state_dismiss_alert();
    }
    if ((j = cJSON_GetObjectItem(root, "test_alert"))) {
        quake_info_t q;
        memset(&q, 0, sizeof(q));
        snprintf(q.id, sizeof(q.id), "test");
        q.valid = true;
        q.mag = 5.1f;
        snprintf(q.place, sizeof(q.place), "Test event, 42 km NE of %s", g_cfg.city);
        q.distance_km = 42;
        q.depth_km = 10;
        q.est_mmi = 6;
        q.age_s = 60;
        q.time_epoch = time_epoch();
        q.interrupt = true;
        q.lat = (float)(g_cfg.home_lat + 0.3);
        q.lon = (float)(g_cfg.home_lon + 0.3);
        app_state_set_quake(&q);
        app_state_raise_alert(g_cfg.quake_interrupt_hold_s);
        ESP_LOGW(TAG, "test alert raised");
    }
    if ((j = cJSON_GetObjectItem(root, "reboot")) && cJSON_IsTrue(j)) {
        cJSON_Delete(root);
        ESP_LOGW(TAG, "reboot requested");
        evlog_add(EV_REBOOT_CMD, 1);
        evlog_flush();
        vTaskDelay(pdMS_TO_TICKS(300));
        esp_restart();
    }

    cJSON_Delete(root);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

static esp_err_t h_art_get(httpd_req_t *req)
{
    FILE *f = fopen("/littlefs/art.jpg", "rb");
    if (!f) {
        httpd_resp_send_404(req);
        return ESP_FAIL;
    }
    httpd_resp_set_type(req, "image/jpeg");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    char buf[1024];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
        if (httpd_resp_send_chunk(req, buf, n) != ESP_OK) {
            fclose(f);
            httpd_resp_sendstr_chunk(req, NULL);
            return ESP_FAIL;
        }
    }
    fclose(f);
    return httpd_resp_send_chunk(req, NULL, 0);
}

/* GET /pomodoro (state), POST /pomodoro {"action":"start|pause|resume|skip|stop",...} */
static esp_err_t h_pomodoro_get(httpd_req_t *req)
{
    if (!authorised(req)) {
        return deny(req);
    }
    pomo_t p;
    feeds_pomo_get(&p);
    return send_json(req, "200 OK", pomo_to_json(&p, feeds_now_s()));
}

static esp_err_t h_pomodoro_post(httpd_req_t *req)
{
    if (!authorised(req)) {
        return deny(req);
    }
    char *body = read_body(req, JSON_MAX);
    if (!body) {
        return send_error(req, "400 Bad Request", "body missing or too large");
    }
    bool ok = feeds_pomo_cmd(body);
    free(body);
    if (!ok) {
        return send_error(req, "400 Bad Request",
                          "action: start|pause|resume|skip|stop; minutes 1..180, rounds 1..12");
    }
    return h_pomodoro_get(req);
}

/* GET /cards, POST /cards (full replace; "popup" shows one now) */
static esp_err_t h_cards_get(httpd_req_t *req)
{
    if (!authorised(req)) {
        return deny(req);
    }
    card_t *c = malloc(sizeof(card_t) * CARD_MAX);   /* heap, only for this request */
    if (!c) {
        return send_error(req, "503 Service Unavailable", "out of memory");
    }
    int n = feeds_cards_get(c, CARD_MAX);
    cJSON *j = cards_to_json(c, n);
    free(c);
    return send_json(req, "200 OK", j);
}

static esp_err_t h_cards_post(httpd_req_t *req)
{
    if (!authorised(req)) {
        return deny(req);
    }
    if (low_memory(req, req->content_len + 4096)) {
        return send_busy(req);
    }
    char *body = read_body(req, 6 * 1024);
    if (!body) {
        return send_error(req, "400 Bad Request", "body missing or too large");
    }
    int popup = -1;
    bool ok = feeds_cards_set(body, &popup);
    free(body);
    if (!ok) {
        return send_error(req, "400 Bad Request", "cards: up to 4, see docs for fields");
    }
    if (popup >= 0) {
        card_t c;
        if (feeds_card_get(popup, &c)) {
            app_state_pin_slide(9 + popup, c.dwell_s);
        }
    }
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

/* POST /stocks: quotes for markets cards, fetched by the apps */
static esp_err_t h_stocks_post(httpd_req_t *req)
{
    if (!authorised(req)) {
        return deny(req);
    }
    if (low_memory(req, req->content_len + 4096)) {
        return send_busy(req);
    }
    char *body = read_body(req, 8 * 1024);
    if (!body) {
        return send_error(req, "400 Bad Request", "body missing or too large");
    }
    bool ok = feeds_stocks_set(body);
    free(body);
    if (!ok) {
        return send_error(req, "400 Bad Request", "quotes: [{sym, price, prev, ...}]");
    }
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

/* POST /media/text?slot=title|artist|lyric|next: a line drawn on the phone
 * (any script) as 4-bit alpha, see feeds/textimg.h. Empty body clears. */
static esp_err_t h_media_text(httpd_req_t *req)
{
    if (!authorised(req)) {
        return deny(req);
    }
    if (low_memory(req, req->content_len)) {
        return send_busy(req);
    }
    char query[48], name[16];
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK ||
        httpd_query_key_value(query, "slot", name, sizeof(name)) != ESP_OK ||
        textimg_slot(name) < 0) {
        return send_error(req, "400 Bad Request", "slot: title, artist, lyric or next");
    }
    int slot = textimg_slot(name);
    if (req->content_len == 0) {
        feeds_text_put(slot, NULL, 0);
    } else {
        /* worst case RLE4: offset table + every row literal with a token per 128 px */
        /* worst case RLE4: a 1024 px title line, every row literal */
        char *body = read_body(req, 4 + 2 * (TEXT_LINE_MAX_H + 1) + TEXT_LINE_MAX_H * (TEXT_LINE_MAX_W / 2 + 9) + 1);
        textimg_t t;
        if (!body || !textimg_check((const uint8_t *)body, req->content_len, &t)) {
            free(body);
            return send_error(req, "400 Bad Request", "text image: raw or RLE4, w 1..216, h 1..112");
        }
        if (!feeds_text_put(slot, (uint8_t *)body, req->content_len)) {
            ESP_LOGW(TAG, "text %s refused: over the %d B budget", name, TEXT_BUDGET);
            return send_busy(req);
        }
    }
    /* the phone learns here whether to keep sending lyric lines */
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, ui_lyrics_view() ? "{\"ok\":true,\"lyrics_view\":true}"
                                                    : "{\"ok\":true,\"lyrics_view\":false}");
}

/* POST /media/map: the current track's song map (feeds/songmap.h) */
static esp_err_t h_media_map(httpd_req_t *req)
{
    if (!authorised(req)) {
        return deny(req);
    }
    if (low_memory(req, req->content_len + 1024)) {
        return send_busy(req);
    }
    char *body = read_body(req, 4096);
    bool ok = body && feeds_song_set(body);
    free(body);
    if (!ok) {
        return send_error(req, "400 Bad Request", "s=ms:key,...&l=ms,... (ascending, <= 48 / 160)");
    }
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

/* POST /media/sync {"offset_ms","bpm","phase_ms"} (all optional): the app's
 * live adjuster and tap tempo for the "song" effect, RAM only, cleared on a
 * track change. offset_ms -10000..10000 is added to the song position;
 * bpm 40..240 with phase_ms (a beat's song time) replaces the map's beat
 * grid, bpm 0 goes back to the map's. Replies with the state in use. */
static esp_err_t h_media_sync(httpd_req_t *req)
{
    if (!authorised(req)) {
        return deny(req);
    }
    char *body = read_body(req, 512);
    cJSON *root = body ? cJSON_Parse(body) : NULL;
    free(body);
    if (!root || !cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return send_error(req, "400 Bad Request", "invalid json");
    }
    const cJSON *o = cJSON_GetObjectItem(root, "offset_ms");
    const cJSON *b = cJSON_GetObjectItem(root, "bpm");
    const cJSON *ph = cJSON_GetObjectItem(root, "phase_ms");
    const char *err = NULL;
    if (o && (!cJSON_IsNumber(o) || o->valuedouble < -10000 || o->valuedouble > 10000)) {
        err = "offset_ms -10000..10000";
    } else if (b && (!cJSON_IsNumber(b) || (b->valuedouble != 0 && (b->valuedouble < 40 || b->valuedouble > 240)))) {
        err = "bpm 0 or 40..240";
    } else if (ph && (!cJSON_IsNumber(ph) || ph->valuedouble < -86400000.0 || ph->valuedouble > 86400000.0)) {
        err = "phase_ms: song time in ms";
    }
    if (err) {
        cJSON_Delete(root);
        return send_error(req, "400 Bad Request", err);
    }
    int32_t offset = o ? (int32_t)o->valuedouble : 0;
    float bpm = b ? (float)b->valuedouble : 0.0f;
    int64_t phase = ph ? (int64_t)ph->valuedouble : 0;
    cJSON_Delete(root);
    feeds_song_sync(o ? &offset : NULL, b ? &bpm : NULL, ph ? &phase : NULL);

    int nsec, nlines;
    cJSON *out = cJSON_CreateObject();
    cJSON_AddBoolToObject(out, "ok", true);
    cJSON_AddBoolToObject(out, "map", feeds_song_info(&nsec, &nlines, &bpm, &offset));
    cJSON_AddNumberToObject(out, "offset_ms", offset);
    cJSON_AddNumberToObject(out, "bpm", bpm);
    return send_json(req, "200 OK", out);
}

/* POST /boot/logo: the boot screen logo as a text image (RLE4/A4 alpha,
 * feeds/textimg.h, up to 8 KB), drawn by the phone from an SVG or PNG and
 * tinted with boot_fg. Empty body removes it. Select with boot_icon "logo". */
static esp_err_t h_boot_logo(httpd_req_t *req)
{
    if (!authorised(req)) {
        return deny(req);
    }
    if (req->content_len == 0) {
        remove(BOOT_LOGO_PATH);
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, "{\"ok\":true}");
    }
    if (req->content_len > BOOT_LOGO_MAX) {
        return send_error(req, "413 Payload Too Large", "logo must be <= 8 KB");
    }
    if (low_memory(req, req->content_len)) {
        return send_busy(req);
    }
    char *body = read_body(req, BOOT_LOGO_MAX + 1);
    textimg_t t;
    if (!body || !textimg_check((const uint8_t *)body, req->content_len, &t)) {
        free(body);
        return send_error(req, "400 Bad Request", "logo: RLE4 or A4 image, w 1..216, h 1..112");
    }
    FILE *f = fopen(BOOT_LOGO_PATH, "wb");
    bool ok = f && fwrite(body, 1, req->content_len, f) == req->content_len;
    if (f) {
        fclose(f);
    }
    free(body);
    if (!ok) {
        remove(BOOT_LOGO_PATH);
        return send_error(req, "500 Internal Server Error", "littlefs write failed");
    }
    ESP_LOGI(TAG, "boot logo %ux%u saved", t.w, t.h);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

/* GET /log: the reliability event log (evlog.c), newest first */
static esp_err_t h_log(httpd_req_t *req)
{
    if (!authorised(req)) {
        return deny(req);
    }
    cJSON *root = cJSON_CreateObject();
    cJSON_AddItemToObject(root, "events", evlog_json());
    return send_json(req, "200 OK", root);
}

/* GET /coredump: the ELF core dump saved by the last crash, straight from the
 * coredump partition (decode with `idf.py coredump-info -c <file>`). */
static esp_err_t h_coredump(httpd_req_t *req)
{
    if (!authorised(req)) {
        return deny(req);
    }
#if !CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH
    httpd_resp_set_status(req, "404 Not Found");
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"error\":\"no core dump\"}");
#else
    size_t addr = 0, size = 0;
    const esp_partition_t *part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
                                                           ESP_PARTITION_SUBTYPE_DATA_COREDUMP, NULL);
    if (!part || esp_core_dump_image_get(&addr, &size) != ESP_OK || size == 0 ||
        addr < part->address || addr + size > part->address + part->size) {
        httpd_resp_set_status(req, "404 Not Found");
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, "{\"error\":\"no core dump\"}");
    }
    httpd_resp_set_type(req, "application/octet-stream");
    httpd_resp_set_hdr(req, "Content-Disposition", "attachment; filename=\"deskclock-core.elf\"");
    char buf[1024];
    for (size_t off = 0; off < size; off += sizeof(buf)) {
        size_t n = size - off < sizeof(buf) ? size - off : sizeof(buf);
        if (esp_partition_read(part, addr - part->address + off, buf, n) != ESP_OK ||
            httpd_resp_send_chunk(req, buf, n) != ESP_OK) {
            httpd_resp_sendstr_chunk(req, NULL);
            return ESP_FAIL;
        }
    }
    return httpd_resp_send_chunk(req, NULL, 0);
#endif
}

static esp_err_t h_led_pixels(httpd_req_t *req)
{
    if (!authorised(req)) {
        return deny(req);
    }
    if (req->content_len != 1 + 3 * 7) {
        return send_error(req, "400 Bad Request", "expected 7 RGB triples");
    }
    uint8_t buf[1 + 3 * 7];
    size_t got = 0;
    while (got < sizeof(buf)) {
        int r = recv_bounded(req, (char *)buf + got, sizeof(buf) - got);
        if (r <= 0) {
            return send_error(req, "400 Bad Request", "short body");
        }
        got += (size_t)r;
    }
    if (buf[0] != 7) {
        return send_error(req, "400 Bad Request", "count must be 7");
    }
    char dur[16] = "10000";
    httpd_req_get_hdr_value_str(req, "X-Duration-Ms", dur, sizeof(dur));
    long ms = strtol(dur, NULL, 10);
    if (ms < 0 || ms > 60000) {
        ms = 10000;
    }
    led_set_pixels(buf + 1, (uint32_t)ms);
    return send_json(req, "200 OK", cJSON_CreateObject());
}

static esp_err_t h_led_pixels_clear(httpd_req_t *req)
{
    if (!authorised(req)) {
        return deny(req);
    }
    led_set_pixels(NULL, 0);
    return send_json(req, "200 OK", cJSON_CreateObject());
}

/* GET /led/state: what the ring shows now, the bytes last sent to the strip
 * (after gamma and the current cap), to check the real ring remotely */
static esp_err_t h_led_state(httpd_req_t *req)
{
    if (!authorised(req)) {
        return deny(req);
    }
    led_state_t s;
    led_state_get(&s);
    cJSON *out = cJSON_CreateObject();
    cJSON_AddStringToObject(out, "mode", s.mode);
    cJSON_AddStringToObject(out, "palette", g_cfg.led_palette);
    cJSON_AddStringToObject(out, "effective_palette", s.palette);
    cJSON_AddBoolToObject(out, "preview", s.preview);
    cJSON_AddBoolToObject(out, "quiet", s.quiet);
    cJSON_AddNumberToObject(out, "ma", (int)(s.ma + 0.5f));
    cJSON *px = cJSON_AddArrayToObject(out, "px");
    for (int i = 0; i < 7; i++) {
        const int rgb[3] = { s.px[i][0], s.px[i][1], s.px[i][2] };
        cJSON_AddItemToArray(px, cJSON_CreateIntArray(rgb, 3));
    }
    return send_json(req, "200 OK", out);
}

static esp_err_t h_effects(httpd_req_t *req)
{
    cJSON *out = cJSON_CreateObject();
    cJSON *modes = cJSON_AddArrayToObject(out, "modes");
    cJSON *in_case = cJSON_AddArrayToObject(out, "in_case");
    for (int i = 0; i < led_effect_count(); i++) {
        const char *name = led_effect_name(i);
        cJSON_AddItemToArray(modes, cJSON_CreateString(name));
        if (led_effect_in_case(name)) {
            cJSON_AddItemToArray(in_case, cJSON_CreateString(name));
        }
    }
    cJSON *boot = cJSON_AddArrayToObject(out, "boot_modes");
    for (int i = 0; i < led_boot_mode_count(); i++) {
        cJSON_AddItemToArray(boot, cJSON_CreateString(led_boot_mode_name(i)));
    }
    return send_json(req, "200 OK", out);
}

static int query_slot(httpd_req_t *req)
{
    char query[64], value[16];
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK) {
        return -1;
    }
    if (httpd_query_key_value(query, "slot", value, sizeof(value)) != ESP_OK) {
        return -1;
    }
    int slot = atoi(value);
    return (slot >= 0 && slot < wallpaper_count()) ? slot : -1;
}

static esp_err_t h_wallpaper_get(httpd_req_t *req)
{
    cJSON *out = cJSON_CreateObject();
    cJSON_AddNumberToObject(out, "count", wallpaper_count());
    cJSON_AddNumberToObject(out, "active", g_cfg.wallpaper_index);
    cJSON_AddBoolToObject(out, "uploading", wallpaper_uploading());
    cJSON *slots = cJSON_AddArrayToObject(out, "slots");
    for (int i = 0; i < wallpaper_count(); i++) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "slot", i);
        cJSON_AddBoolToObject(o, "present", wallpaper_present(i));
        cJSON_AddStringToObject(o, "name", wallpaper_name(i));
        cJSON_AddItemToArray(slots, o);
    }
    /* send_json() takes ownership of `out`. */
    return send_json(req, "200 OK", out);
}

static esp_err_t h_wallpaper_post(httpd_req_t *req)
{
    if (!authorised(req)) {
        return deny(req);
    }
    if (wallpaper_uploading()) {
        return send_error(req, "503 Service Unavailable", "upload already running");
    }
    int slot = query_slot(req);
    if (slot < 0) {
        return send_error(req, "400 Bad Request", "slot must be 0..2");
    }
    if (slot == g_cfg.wallpaper_index) {
        return send_error(req, "409 Conflict", "upload to a non-active slot");
    }
    bool raw = false;
    {
        char query[64], value[16];
        if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK &&
            httpd_query_key_value(query, "format", value, sizeof(value)) == ESP_OK) {
            raw = strcmp(value, "rgb565") == 0;
        }
    }
    if (req->content_len < 3 || req->content_len > (raw ? 158 : 160) * 1024) {
        return send_error(req, "413 Payload Too Large", "image too large");
    }
    char name[32] = "Photo";
    httpd_req_get_hdr_value_str(req, "X-Wall-Name", name, sizeof(name));
    char crc_hex[12] = "";
    bool has_crc = httpd_req_get_hdr_value_str(req, "X-Wall-Crc32", crc_hex,
                                               sizeof(crc_hex)) == ESP_OK;
    uint32_t want_crc = has_crc ? (uint32_t)strtoul(crc_hex, NULL, 16) : 0;

    if (!wallpaper_upload(req, slot, name, raw, has_crc, want_crc)) {
        if (wallpaper_last_upload_busy()) {
            return send_busy(req);
        }
        return send_error(req, "400 Bad Request", "image decode or flash write failed");
    }
    cJSON *out = cJSON_CreateObject();
    cJSON_AddBoolToObject(out, "ok", true);
    cJSON_AddNumberToObject(out, "slot", slot);
    return send_json(req, "200 OK", out);
}

static esp_err_t h_wallpaper_source(httpd_req_t *req)
{
    int slot = query_slot(req);
    if (slot < 0) {
        return send_error(req, "400 Bad Request", "slot must be 0..2");
    }
    char path[40];
    snprintf(path, sizeof(path), "/littlefs/wall_src_%d.jpg", slot);
    FILE *f = fopen(path, "rb");
    if (!f) {
        httpd_resp_send_404(req);
        return ESP_FAIL;
    }
    httpd_resp_set_type(req, "image/jpeg");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    char buf[1024];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
        if (httpd_resp_send_chunk(req, buf, n) != ESP_OK) {
            fclose(f);
            httpd_resp_sendstr_chunk(req, NULL);
            return ESP_FAIL;
        }
    }
    fclose(f);
    return httpd_resp_send_chunk(req, NULL, 0);
}

static esp_err_t h_wallpaper_preview(httpd_req_t *req)
{
    int slot = query_slot(req);
    if (slot < 0) {
        return send_error(req, "400 Bad Request", "slot must be 0..2");
    }
    char path[40];
    snprintf(path, sizeof(path), "/littlefs/wall_preview_%d.jpg", slot);
    FILE *f = fopen(path, "rb");
    if (!f) {
        httpd_resp_send_404(req);
        return ESP_FAIL;
    }
    httpd_resp_set_type(req, "image/jpeg");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    char buf[512];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
        if (httpd_resp_send_chunk(req, buf, n) != ESP_OK) {
            fclose(f);
            httpd_resp_sendstr_chunk(req, NULL);
            return ESP_FAIL;
        }
    }
    fclose(f);
    return httpd_resp_send_chunk(req, NULL, 0);
}

static esp_err_t h_root(httpd_req_t *req)
{
    char page[1024];
    snprintf(page, sizeof(page),
             "<!doctype html><meta name=viewport content='width=device-width'>"
             "<title>Desk Clock</title><body style='font:16px system-ui;background:#0b0d12;color:#e8eaf0;padding:24px'>"
             "<h1>Desk Clock</h1>"
             "<p>%s.local &middot; %s &middot; fw %s</p>"
             "<p>To pair a phone, hold the pad on the clock for 3 seconds and scan the code "
             "it shows with the Desk Clock app.</p>"
             "<p>POST /notify, /media, /media/art, /wallpaper and /cmd need "
             "<code>X-Auth-Token</code>.</p>"
             "<p><a style='color:#ffb020' href='/status'>/status</a> (will 401 without the header)</p>",
             g_cfg.hostname, wifi_ip(), FW_VERSION);
    httpd_resp_set_type(req, "text/html");
    return httpd_resp_sendstr(req, page);
}

void http_server_start(void)
{
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.server_port = CONFIG_DESKCLOCK_API_PORT;
    cfg.max_uri_handlers = 32;   /* 31 today */
    /* PEM parse + ECDSA P-256 verify for /update run in this task. 6144 B
     * left too little margin for mbedTLS; 2 KB more buys a safe OTA. */
    cfg.stack_size = 8192;
    cfg.max_open_sockets = 4;
    cfg.backlog_conn = 3;
    cfg.core_id = 0;
    cfg.lru_purge_enable = true;
    cfg.recv_wait_timeout = 10;
    cfg.send_wait_timeout = 10;

    if (httpd_start(&s_server, &cfg) != ESP_OK) {
        ESP_LOGE(TAG, "httpd_start failed");
        return;
    }

    static const httpd_uri_t uris[] = {
        { .uri = "/health",     .method = HTTP_GET,  .handler = h_health },
        { .uri = "/",           .method = HTTP_GET,  .handler = h_root },
        { .uri = "/status",     .method = HTTP_GET,  .handler = h_status },
        { .uri = "/config",     .method = HTTP_GET,  .handler = h_config_get },
        { .uri = "/config",     .method = HTTP_POST, .handler = h_config_post },
        { .uri = "/notify",     .method = HTTP_POST, .handler = h_notify },
        { .uri = "/media",      .method = HTTP_POST, .handler = h_media },
        { .uri = "/media/art",  .method = HTTP_POST, .handler = h_media_art },
        { .uri = "/cmd",        .method = HTTP_POST, .handler = h_cmd },
        { .uri = "/art.jpg",    .method = HTTP_GET,  .handler = h_art_get },
        { .uri = "/boot/logo",  .method = HTTP_POST, .handler = h_boot_logo },
        { .uri = "/log",        .method = HTTP_GET,  .handler = h_log },
        { .uri = "/media/map",  .method = HTTP_POST, .handler = h_media_map },
        { .uri = "/media/sync", .method = HTTP_POST, .handler = h_media_sync },
        { .uri = "/coredump",   .method = HTTP_GET,  .handler = h_coredump },
        { .uri = "/pomodoro",   .method = HTTP_GET,  .handler = h_pomodoro_get },
        { .uri = "/pomodoro",   .method = HTTP_POST, .handler = h_pomodoro_post },
        { .uri = "/cards",      .method = HTTP_GET,  .handler = h_cards_get },
        { .uri = "/cards",      .method = HTTP_POST, .handler = h_cards_post },
        { .uri = "/stocks",     .method = HTTP_POST, .handler = h_stocks_post },
        { .uri = "/media/text", .method = HTTP_POST, .handler = h_media_text },
        { .uri = "/effects",           .method = HTTP_GET,  .handler = h_effects },
        { .uri = "/wifi",              .method = HTTP_POST, .handler = h_wifi },
        { .uri = "/quake",             .method = HTTP_POST, .handler = h_quake },
        { .uri = "/led/pixels",        .method = HTTP_POST, .handler = h_led_pixels },
        { .uri = "/led/pixels",        .method = HTTP_DELETE, .handler = h_led_pixels_clear },
        { .uri = "/led/state",         .method = HTTP_GET,  .handler = h_led_state },
        { .uri = "/wallpaper",         .method = HTTP_GET,  .handler = h_wallpaper_get },
        { .uri = "/wallpaper",         .method = HTTP_POST, .handler = h_wallpaper_post },
        { .uri = "/wallpaper/preview", .method = HTTP_GET,  .handler = h_wallpaper_preview },
        { .uri = "/wallpaper/source",  .method = HTTP_GET,  .handler = h_wallpaper_source },
    };
    for (size_t i = 0; i < sizeof(uris) / sizeof(uris[0]); i++) {
        httpd_uri_t u = uris[i];
        u.user_ctx = (void *)u.handler;     /* timed by the hang watchdog */
        u.handler = timed_handler;
        httpd_register_uri_handler(s_server, &u);
    }
    ESP_LOGI(TAG, "HTTP on :%d", CONFIG_DESKCLOCK_API_PORT);
}
