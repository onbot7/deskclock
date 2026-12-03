#include "lastfm.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "cJSON.h"
#include "app_state.h"
#include "art.h"
#include "config.h"
#include "util/http_get.h"

static const char *TAG = "lastfm";
static char s_last_art[ART_ID_LEN];
static int64_t s_last_poll_us;

/* Hash of Last.fm's grey "no cover" star; treat it as no art. */
#define LASTFM_NO_ART "2a96cbd8b46e442fc41c2b86b821562f"

/* Track images are .../i/u/<size>/<hash>.<ext>. Ask the CDN for 64s/<hash>.png:
 * a 64x64 non-interlaced PNG (16 KB of scanlines for pngdec). The 300x300
 * .jpg is progressive, which TJPGD cannot decode, and 64s .jpg is a 404. */
static bool art_url_64s(const char *src, char *dst, size_t len)
{
    const char *seg = strstr(src, "/i/u/");
    if (!seg || strstr(src, LASTFM_NO_ART)) {
        return false;
    }
    seg += 5;
    const char *file = strrchr(seg, '/');
    if (!file) {
        return false;
    }
    file++;
    size_t hash_len = strcspn(file, ".?");
    if (hash_len == 0) {
        return false;
    }
    int n = snprintf(dst, len, "%.*s64s/%.*s.png", (int)(seg - src), src, (int)hash_len, file);
    return n > 0 && (size_t)n < len;
}

static uint32_t fnv1a(const char *s)
{
    uint32_t h = 2166136261u;
    while (*s) {
        h ^= (uint8_t)*s++;
        h *= 16777619u;
    }
    return h;
}

static const char *jstr(const cJSON *obj, const char *key)
{
    if (!obj) {
        return NULL;
    }
    const cJSON *v = cJSON_GetObjectItem(obj, key);
    return (v && cJSON_IsString(v)) ? v->valuestring : NULL;
}

static bool jtrue(const cJSON *obj, const char *key)
{
    if (!obj) {
        return false;
    }
    const cJSON *v = cJSON_GetObjectItem(obj, key);
    if (!v) {
        return false;
    }
    if (cJSON_IsTrue(v)) {
        return true;
    }
    if (cJSON_IsString(v)) {
        return strcmp(v->valuestring, "1") == 0 || strcmp(v->valuestring, "true") == 0;
    }
    return false;
}

void lastfm_init(void)
{
    s_last_art[0] = '\0';
    s_last_poll_us = 0;
}

void lastfm_poll(void)
{
    if (!g_cfg.lastfm_key[0] || !g_cfg.lastfm_user[0]) {
        return;
    }
    int64_t now = esp_timer_get_time();
    if (now - s_last_poll_us < 30LL * 1000000) {
        return;
    }
    s_last_poll_us = now;

    /* The phone is authoritative while its heartbeat is fresh. */
    app_state_t st;
    app_state_copy(&st);
    if (strcmp(st.media.source, "APP") == 0 &&
        st.media.pos_ts_us > 0 &&
        now - st.media.pos_ts_us < (int64_t)g_cfg.app_presence_timeout_s * 1000000) {
        return;
    }

    char url[640];
    snprintf(url, sizeof(url),
             "https://ws.audioscrobbler.com/2.0/?method=user.getRecentTracks"
             "&user=%s&api_key=%s&format=json&limit=1&extended=1",
             g_cfg.lastfm_user, g_cfg.lastfm_key);

    /* limit=1 replies are ~3 KB; 32 KB at once starved the TLS clients */
    char *body = malloc(8192);
    if (!body) {
        return;
    }
    int n = http_get(url, body, 8192);
    if (n <= 0) {
        ESP_LOGW(TAG, "recent tracks fetch failed");
        free(body);
        return;
    }

    cJSON *root = cJSON_Parse(body);
    free(body);
    if (!root) {
        ESP_LOGW(TAG, "invalid JSON");
        return;
    }

    const cJSON *arr = cJSON_GetObjectItem(cJSON_GetObjectItem(root, "recenttracks"), "track");
    const cJSON *t = cJSON_IsArray(arr) ? cJSON_GetArrayItem(arr, 0) : NULL;
    if (!t) {
        ESP_LOGW(TAG, "no tracks");
        cJSON_Delete(root);
        return;
    }

    const char *title = jstr(t, "name");
    const cJSON *ca = cJSON_GetObjectItem(t, "artist");
    const cJSON *cal = cJSON_GetObjectItem(t, "album");
    const char *artist = jstr(ca, "#text");
    if (!artist) {
        artist = jstr(ca, "name");   /* extended=1 uses "name" for the artist */
    }
    const char *album = jstr(cal, "#text");
    if (!album) {
        album = jstr(cal, "name");
    }
    bool nowplaying = jtrue(cJSON_GetObjectItem(t, "@attr"), "nowplaying");

    media_info_t m;
    memset(&m, 0, sizeof(m));
    snprintf(m.source, sizeof(m.source), "%s", nowplaying ? "LASTFM" : "LAST PLAYED");
    if (title) {
        snprintf(m.title, sizeof(m.title), "%s", title);
    }
    if (artist) {
        snprintf(m.artist, sizeof(m.artist), "%s", artist);
    }
    if (album) {
        snprintf(m.album, sizeof(m.album), "%s", album);
    }
    m.playing = nowplaying;
    m.loved = jtrue(t, "loved");
    m.has_plays = false;

    /* Always use track.image, never artist.image. Any size will do: the URL
     * is rewritten to the 64s PNG (the art is blurred to <=80x80 anyway). */
    const cJSON *imgs = cJSON_GetObjectItem(t, "image");
    char img_url[512] = "";
    const char *img = NULL;
    if (cJSON_IsArray(imgs)) {
        for (int i = cJSON_GetArraySize(imgs) - 1; i >= 0; i--) {
            const char *u = jstr(cJSON_GetArrayItem(imgs, i), "#text");
            if (u && u[0] == 'h' && art_url_64s(u, img_url, sizeof(img_url))) {
                img = img_url;
                break;
            }
        }
    }

    char art_id[ART_ID_LEN] = "";
    if (title && artist) {
        char key[1024];
        snprintf(key, sizeof(key), "%s|%s|%s", artist, title, img ? img : "");
        snprintf(art_id, sizeof(art_id), "%08lx", (unsigned long)fnv1a(key));
    }

    if (img && art_id[0] && strcmp(art_id, s_last_art) != 0) {
        /* the 64 px PNG; sharp covers come from the phone app */
        if (http_get_file(img, "/littlefs/art.jpg") == 0) {
            snprintf(s_last_art, sizeof(s_last_art), "%s", art_id);
            art_saved(art_id);
        } else {
            ESP_LOGW(TAG, "art download failed");
        }
    }
    snprintf(m.art_id, sizeof(m.art_id), "%s", s_last_art);

    app_state_set_media(&m);
    if (s_last_art[0]) {
        app_state_set_art_id(s_last_art);
    }
    cJSON_Delete(root);
    ESP_LOGI(TAG, "%s: %s - %s%s", m.source, m.artist, m.title,
             img ? "" : " (no track art)");
}
