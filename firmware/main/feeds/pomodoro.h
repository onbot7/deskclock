#pragma once
/* Pomodoro focus timer (slide 6), driven from the apps with POST /pomodoro
 * and run by the clock itself. Pure C on monotonic seconds; host-tested by
 * firmware/test/feeds/test_pomodoro.c. */
#include <stdbool.h>
#include <stdint.h>
#include "cJSON.h"

typedef enum { POMO_IDLE = 0, POMO_WORK, POMO_BREAK, POMO_LONG } pomo_phase_t;
typedef enum { POMO_START, POMO_PAUSE, POMO_RESUME, POMO_SKIP, POMO_STOP } pomo_action_t;
typedef enum { POMO_EV_NONE, POMO_EV_PHASE, POMO_EV_DONE } pomo_event_t;

typedef struct {
    pomo_action_t action;
    int work_s, break_s, long_s;    /* start only; defaults 25/5/15 min */
    int rounds;                     /* work rounds before the long break, 1..12, default 4 */
    char label[24];                 /* e.g. "Study", shown on the slide */
} pomo_cmd_t;

typedef struct {
    pomo_phase_t phase;
    int round, rounds;
    int work_s, break_s, long_s;
    int64_t ends_at;                /* monotonic s; valid while running */
    int left_s;                     /* remaining while paused */
    bool paused;
    char label[24];
} pomo_t;

/* {"action":"start|pause|resume|skip|stop","work_min":25,"break_min":5,
 *  "long_min":15,"rounds":4,"label":"..."}. Minutes 1..180. */
bool pomo_parse(const char *json, pomo_cmd_t *out);

void pomo_apply(pomo_t *p, const pomo_cmd_t *c, int64_t now);
/* Advances finished phases (catching up if ticks were late). */
pomo_event_t pomo_tick(pomo_t *p, int64_t now);
bool pomo_active(const pomo_t *p);
int  pomo_remaining(const pomo_t *p, int64_t now);
int  pomo_progress_pct(const pomo_t *p, int64_t now);   /* of the current phase */
cJSON *pomo_to_json(const pomo_t *p, int64_t now);
