#include <math.h>
#include "feeds_store.h"
#include "songmap.h"

#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"
#include "time_sync.h"
#include "esp_timer.h"
#include <stdint.h>

static const char *TAG = "feeds";
static SemaphoreHandle_t s_mu;

static pomo_t s_pomo;          /* RAM only: a reboot ends the session */

static struct {
    int n;
    card_t c[CARD_MAX];
} s_cards;
static uint32_t s_cards_gen;

static stk_quote_t s_quotes[STK_MAX];
static int s_nquotes;
static int64_t s_quotes_us;
static uint32_t s_quotes_gen;
static int s_alert_mask[CARD_MAX];
static uint8_t *s_text_pending[TEXT_SLOTS];
static size_t s_text_plen[TEXT_SLOTS];    /* bytes waiting for the UI */
static size_t s_text_llen[TEXT_SLOTS];    /* bytes the UI holds (adopted) */
static bool s_text_dirty[TEXT_SLOTS];
static volatile bool s_alert_new;

static void blob_load(const char *key, void *dst, size_t len)
{
    nvs_handle_t h;
    if (nvs_open("feeds", NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    size_t got = len;
    if (nvs_get_blob(h, key, dst, &got) != ESP_OK || got != len) {
        memset(dst, 0, len);    /* missing or from an older layout */
    }
    nvs_close(h);
}

static void blob_save(const char *key, const void *src, size_t len)
{
    nvs_handle_t h;
    if (nvs_open("feeds", NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    if (nvs_set_blob(h, key, src, len) != ESP_OK || nvs_commit(h) != ESP_OK) {
        ESP_LOGW(TAG, "save %s failed", key);
    }
    nvs_close(h);
}

void feeds_init(void)
{
    if (!s_mu) {
        s_mu = xSemaphoreCreateMutex();
    }
    blob_load("cards", &s_cards, sizeof(s_cards));
    if (s_cards.n < 0 || s_cards.n > CARD_MAX) {
        s_cards.n = 0;
    }
    ESP_LOGI(TAG, "%d cards", s_cards.n);
}

int64_t feeds_now_s(void)
{
    return esp_timer_get_time() / 1000000;
}

bool feeds_pomo_cmd(const char *json)
{
    pomo_cmd_t c;
    if (!pomo_parse(json, &c)) {
        return false;
    }
    xSemaphoreTake(s_mu, portMAX_DELAY);
    pomo_apply(&s_pomo, &c, feeds_now_s());
    xSemaphoreGive(s_mu);
    return true;
}

void feeds_pomo_get(pomo_t *out)
{
    xSemaphoreTake(s_mu, portMAX_DELAY);
    *out = s_pomo;
    xSemaphoreGive(s_mu);
}

pomo_event_t feeds_pomo_tick(void)
{
    xSemaphoreTake(s_mu, portMAX_DELAY);
    pomo_event_t ev = pomo_tick(&s_pomo, feeds_now_s());
    xSemaphoreGive(s_mu);
    return ev;
}

static int stamp_cards(int64_t now)
{
    int k = 0;
    if (now < 1700000000) {
        return 0;
    }
    for (int i = 0; i < s_cards.n; i++) {
        if (s_cards.c[i].type == CARD_MESSAGE && s_cards.c[i].msg.received <= 0) {
            s_cards.c[i].msg.received = now;
            k++;
        }
    }
    return k;
}

bool feeds_cards_set(const char *json, int *popup)
{
    card_t *c = malloc(sizeof(card_t) * CARD_MAX);   /* heap, only while parsing */
    if (!c) {
        return false;
    }
    /* parse and save outside the lock: the UI reads cards under it every
     * frame, and an NVS write can take a while */
    int n = cards_parse(json, c, CARD_MAX, popup);
    if (n < 0) {
        free(c);
        return false;
    }
    xSemaphoreTake(s_mu, portMAX_DELAY);
    for (int i = 0; i < n; i++) {
        bool same = i < s_cards.n && s_cards.c[i].type == CARD_MESSAGE && c[i].type == CARD_MESSAGE &&
                    strcmp(s_cards.c[i].msg.text, c[i].msg.text) == 0;
        c[i].msg.received = same ? s_cards.c[i].msg.received : 0;
    }
    s_cards.n = n;
    memcpy(s_cards.c, c, sizeof(c[0]) * (size_t)n);
    stamp_cards(time_epoch());
    s_cards_gen++;
    /* snapshot for the save, reusing the parse buffer */
    int sn = s_cards.n;
    memcpy(c, s_cards.c, sizeof(c[0]) * CARD_MAX);
    xSemaphoreGive(s_mu);

    typeof(s_cards) *snap = malloc(sizeof(s_cards));
    if (snap) {
        memset(snap, 0, sizeof(*snap));
        snap->n = sn;
        memcpy(snap->c, c, sizeof(c[0]) * CARD_MAX);
        blob_save("cards", snap, sizeof(*snap));
        free(snap);
    } else {
        xSemaphoreTake(s_mu, portMAX_DELAY);
        blob_save("cards", &s_cards, sizeof(s_cards));
        xSemaphoreGive(s_mu);
    }
    free(c);
    return true;
}

int feeds_cards_get(card_t *out, int max)
{
    xSemaphoreTake(s_mu, portMAX_DELAY);
    int n = s_cards.n < max ? s_cards.n : max;
    memcpy(out, s_cards.c, sizeof(out[0]) * (size_t)n);
    xSemaphoreGive(s_mu);
    return n;
}

bool feeds_card_get(int index, card_t *out)
{
    xSemaphoreTake(s_mu, portMAX_DELAY);
    bool ok = index >= 0 && index < s_cards.n;
    if (ok) {
        *out = s_cards.c[index];
    }
    xSemaphoreGive(s_mu);
    return ok;
}

uint32_t feeds_cards_gen(void)
{
    return s_cards_gen;
}

bool feeds_stocks_set(char *json)
{
    stk_quote_t *q = malloc(sizeof(stk_quote_t) * STK_MAX);
    if (!q) {
        return false;
    }
    int n = stocks_parse(json, q, STK_MAX);      /* outside the lock: the UI reads under it */
    if (n < 0) {
        free(q);
        return false;
    }
    xSemaphoreTake(s_mu, portMAX_DELAY);
    memcpy(s_quotes, q, sizeof(q[0]) * (size_t)n);
    free(q);
    s_nquotes = n;
    s_quotes_us = esp_timer_get_time();
    s_quotes_gen++;
    for (int i = 0; i < s_cards.n; i++) {
        if (s_cards.c[i].type != CARD_STOCKS || !s_cards.c[i].enabled) {
            continue;
        }
        int mask = stocks_alerts(&s_cards.c[i], s_quotes, s_nquotes);
        if (mask & ~s_alert_mask[i]) {
            s_alert_new = true;         /* a symbol newly crossed its threshold */
        }
        s_alert_mask[i] = mask;
    }
    xSemaphoreGive(s_mu);
    return true;
}

int feeds_stocks_get(stk_quote_t *out, int max)
{
    xSemaphoreTake(s_mu, portMAX_DELAY);
    int n = s_nquotes < max ? s_nquotes : max;
    memcpy(out, s_quotes, sizeof(out[0]) * (size_t)n);
    xSemaphoreGive(s_mu);
    return n;
}

int64_t feeds_stocks_age_us(void)
{
    return s_quotes_us ? esp_timer_get_time() - s_quotes_us : INT64_MAX;
}

bool feeds_stocks_has(const char *sym)
{
    xSemaphoreTake(s_mu, portMAX_DELAY);
    bool found = false;
    for (int i = 0; i < s_nquotes && !found; i++) {
        found = strcmp(s_quotes[i].sym, sym) == 0;
    }
    xSemaphoreGive(s_mu);
    return found;
}

uint32_t feeds_stocks_gen(void)
{
    return s_quotes_gen;
}

bool feeds_text_put(int slot, uint8_t *body, size_t len)
{
    if (slot < 0 || slot >= TEXT_SLOTS) {
        free(body);
        return false;
    }
    if (!body) {
        len = 0;
    }
    xSemaphoreTake(s_mu, portMAX_DELAY);
    size_t total = len;
    for (int i = 0; i < TEXT_SLOTS; i++) {
        total += s_text_llen[i] + (i == slot ? 0 : s_text_plen[i]);
    }
    /* the slot's own live image is freed once the UI adopts this one, but
     * both exist until then, so it counts */
    bool ok = !body || total <= TEXT_BUDGET;
    if (ok) {
        free(s_text_pending[slot]);         /* an unadopted older line */
        s_text_pending[slot] = body;
        s_text_plen[slot] = len;
        s_text_dirty[slot] = true;
    }
    xSemaphoreGive(s_mu);
    if (!ok) {
        free(body);
    }
    return ok;
}

void feeds_text_clear_all(void)
{
    for (int i = 0; i < TEXT_SLOTS; i++) {
        feeds_text_put(i, NULL, 0);
    }
}

bool feeds_text_take(int slot, uint8_t **body, size_t *len)
{
    xSemaphoreTake(s_mu, portMAX_DELAY);
    bool dirty = s_text_dirty[slot];
    if (dirty) {
        *body = s_text_pending[slot];
        *len = s_text_plen[slot];
        s_text_llen[slot] = s_text_plen[slot];
        s_text_pending[slot] = NULL;
        s_text_plen[slot] = 0;
        s_text_dirty[slot] = false;
    }
    xSemaphoreGive(s_mu);
    return dirty;
}

static songmap_t s_song;
static bool s_song_ok;
/* live sync (POST /media/sync), RAM only */
static int32_t s_sync_offset;
static float s_sync_bpm;
static int64_t s_sync_phase;
static bool s_sync_has_phase;

bool feeds_song_set(const char *body)
{
    songmap_t *m = malloc(sizeof(*m));
    if (!m) {
        return false;
    }
    bool ok = songmap_parse(body, m);
    if (ok) {
        xSemaphoreTake(s_mu, portMAX_DELAY);
        s_song = *m;
        s_song_ok = true;
        xSemaphoreGive(s_mu);
    }
    free(m);
    return ok;
}

void feeds_song_clear(void)
{
    xSemaphoreTake(s_mu, portMAX_DELAY);
    s_song_ok = false;
    s_sync_offset = 0;
    s_sync_bpm = 0.0f;
    s_sync_has_phase = false;
    xSemaphoreGive(s_mu);
}

void feeds_song_sync(const int32_t *offset_ms, const float *bpm, const int64_t *phase_ms)
{
    xSemaphoreTake(s_mu, portMAX_DELAY);
    if (offset_ms) {
        s_sync_offset = *offset_ms;
    }
    if (bpm) {
        s_sync_bpm = *bpm > 0.0f ? *bpm : 0.0f;
        if (*bpm <= 0.0f && !phase_ms) {
            s_sync_has_phase = false;
        }
    }
    if (phase_ms) {
        s_sync_phase = *phase_ms;
        s_sync_has_phase = true;
    }
    xSemaphoreGive(s_mu);
}

/* the grid in use: tap tempo, else the map's; under s_mu */
static float grid_locked(int64_t *phase)
{
    float bpm = s_sync_bpm > 0.0f ? s_sync_bpm : (s_song_ok ? s_song.bpm : 0.0f);
    *phase = s_sync_has_phase ? s_sync_phase : (s_song_ok ? (int64_t)s_song.beat_ofs_ms : 0);
    return bpm;
}

bool feeds_song_info(int *sections, int *lines, float *bpm, int32_t *offset_ms)
{
    xSemaphoreTake(s_mu, portMAX_DELAY);
    bool ok = s_song_ok;
    int64_t phase;
    *sections = ok ? s_song.nsec : 0;
    *lines = ok ? s_song.nlines : 0;
    *bpm = grid_locked(&phase);
    *offset_ms = s_sync_offset;
    xSemaphoreGive(s_mu);
    return ok;
}

void feeds_song_sample(uint32_t pos_ms, song_sample_t *o)
{
    memset(o, 0, sizeof(*o));
    o->since_sec = o->since_line = o->since_beat = UINT32_MAX;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    int64_t p = (int64_t)pos_ms + s_sync_offset;
    uint32_t pos = p < 0 ? 0 : (uint32_t)p;
    if (s_song_ok) {
        int i = songmap_section_at(&s_song, pos);
        int l = songmap_line_at(&s_song, pos);
        o->map = true;
        o->key = i >= 0 ? s_song.sec_key[i] : 0;
        o->prev_key = i > 0 ? s_song.sec_key[i - 1] : o->key;
        o->since_sec = i >= 0 ? pos - s_song.sec_ms[i] : UINT32_MAX;
        o->since_line = l >= 0 ? pos - s_song.line_ms[l] : UINT32_MAX;
    }
    int64_t phase;
    float bpm = grid_locked(&phase);
    if (!songmap_beat(bpm, phase, p, &o->since_beat, &o->beat_ms, &o->beat_n)) {
        o->since_beat = UINT32_MAX;
        o->beat_ms = 0;
    }
    xSemaphoreGive(s_mu);
}

bool feeds_alert_take(void)
{
    bool a = s_alert_new;
    s_alert_new = false;
    return a;
}

void feeds_tick(void)
{
    xSemaphoreTake(s_mu, portMAX_DELAY);
    if (stamp_cards(time_epoch()) > 0) {
        blob_save("cards", &s_cards, sizeof(s_cards));
        s_cards_gen++;
    }
    xSemaphoreGive(s_mu);
}

