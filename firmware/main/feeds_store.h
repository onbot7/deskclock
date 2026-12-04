#pragma once
/* Thread-safe home for the app-fed slides' data (countdown, cards, stocks,
 * pc). Parsing lives in feeds/ (host-tested); this adds the mutex, NVS
 * persistence and receive timestamps. */
#include <stdbool.h>
#include "pomodoro.h"
#include "cards.h"
#include "stocks.h"
#include "textimg.h"

void feeds_init(void);           /* after nvs_flash_init / config_init */

/* POST /pomodoro: start/pause/resume/skip/stop. False on invalid input. */
bool feeds_pomo_cmd(const char *json);
void feeds_pomo_get(pomo_t *out);
/* Once a second from the UI: advances finished phases. */
pomo_event_t feeds_pomo_tick(void);
int64_t feeds_now_s(void);                  /* monotonic seconds used by the timer */

/* Full replace from a POST /cards body. A message keeps its "received" time
 * when its text is unchanged, else gets now. *popup = card to show now or -1. */
bool feeds_cards_set(const char *json, int *popup);
int  feeds_cards_get(card_t *out, int max);
bool feeds_card_get(int index, card_t *out);     /* false if no such card */
uint32_t feeds_cards_gen(void);                  /* bumps on every change */

/* POST /stocks: replaces the quotes (RAM only). False on bad JSON. Raises a
 * price alert (see feeds_alert_take) once per symbol per crossing. */
bool feeds_stocks_set(char *json);
int  feeds_stocks_get(stk_quote_t *out, int max);
int64_t feeds_stocks_age_us(void);              /* since the last push; INT64_MAX if never */
bool feeds_stocks_has(const char *sym);
uint32_t feeds_stocks_gen(void);
/* True once after a new alert crossing; the UI blinks the ring for 10 s. */
bool feeds_alert_take(void);

/* POST /pc from the Linux app: latest stats plus a CPU history ring. */

/* Phone-drawn text for the music slide (POST /media/text). The body (owned
 * malloc buffer, already checked) waits in a pending slot; the UI adopts it
 * on its own task so it never frees a buffer mid-draw. body NULL = clear.
 * All text (held by the UI + waiting) stays under TEXT_BUDGET bytes: a put
 * over it is refused (body freed, false) and the app retries. */
#define TEXT_BUDGET (12 * 1024)
bool feeds_text_put(int slot, uint8_t *body, size_t len);
void feeds_text_clear_all(void);              /* new track: drop old lines */
/* UI task: true if the slot changed; body and len get the new buffer (or NULL)
 * and the caller now owns it. */
bool feeds_text_take(int slot, uint8_t **body, size_t *len);

/* Song map for the "song" LED effect (POST /media/map) and the live sync
 * (POST /media/sync). Both are cleared on every track change. */
bool feeds_song_set(const char *body);
void feeds_song_clear(void);

/* Live sync from the app. NULL = leave as is. offset_ms (-10000..10000) is
 * added to the playback position for every song lookup (positive: the ring
 * runs earlier). bpm > 0 with phase_ms (a beat's song time) replaces the
 * map's beat grid (tap tempo); bpm 0 drops the tap tempo (and its phase,
 * unless one is given) and the map's grid is used again. */
void feeds_song_sync(const int32_t *offset_ms, const float *bpm, const int64_t *phase_ms);

/* For /status: whether a map is loaded, its size, the tempo in use (tap or
 * map, 0 = none) and the sync offset. */
bool feeds_song_info(int *sections, int *lines, float *bpm, int32_t *offset_ms);

typedef struct {
    bool map;                       /* sections/lines valid */
    int key, prev_key;              /* current and previous section key */
    uint32_t since_sec, since_line; /* ms since the section / lyric line began, UINT32_MAX if none */
    uint32_t since_beat, beat_ms;   /* beat grid; beat_ms 0 = no tempo known */
    int32_t beat_n;                 /* the beat's index on the grid */
} song_sample_t;

/* At playback position pos_ms (before the sync offset, which this adds). */
void feeds_song_sample(uint32_t pos_ms, song_sample_t *out);

/* Every few seconds from the net task once the time is known. */
void feeds_tick(void);
