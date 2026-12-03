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

/* Song map for the "song" LED effect (POST /media/map, feeds/songmap.h).
 * Cleared on every track change. */
bool feeds_song_set(const char *body);
void feeds_song_clear(void);
/* At playback position pos_ms: current and previous section key, ms since
 * the section began and since the last lyric line (UINT32_MAX if none).
 * False when there is no map for this track. */
bool feeds_song_sample(uint32_t pos_ms, int *key, int *prev_key, uint32_t *since_sec, uint32_t *since_line,
                       uint32_t *since_beat, uint32_t *beat_ms);

/* Every few seconds from the net task once the time is known. */
void feeds_tick(void);
