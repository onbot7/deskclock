#include "pomodoro.h"

#include <string.h>
#include "feeds_util.h"

static bool minutes(const cJSON *o, const char *key, int def_min, int *out_s)
{
    double v;
    if (!cJSON_GetObjectItemCaseSensitive(o, key)) {
        *out_s = def_min * 60;
        return true;
    }
    if (!json_num(o, key, &v) || v != (double)(int)v || v < 1 || v > 180) {
        return false;
    }
    *out_s = (int)v * 60;
    return true;
}

bool pomo_parse(const char *json, pomo_cmd_t *out)
{
    static const char *const names[] = { "start", "pause", "resume", "skip", "stop" };
    memset(out, 0, sizeof(*out));
    cJSON *root = cJSON_Parse(json);
    if (!root) {
        return false;
    }
    char act[16] = "";
    bool ok = json_str(root, "action", act, sizeof(act));
    int found = -1;
    for (int i = 0; ok && i < 5; i++) {
        if (strcmp(act, names[i]) == 0) {
            found = i;
        }
    }
    ok = found >= 0;
    if (ok) {
        out->action = (pomo_action_t)found;
    }
    if (ok && out->action == POMO_START) {
        double r = 4;
        const cJSON *rr = cJSON_GetObjectItemCaseSensitive(root, "rounds");
        ok = minutes(root, "work_min", 25, &out->work_s) &&
             minutes(root, "break_min", 5, &out->break_s) &&
             minutes(root, "long_min", 15, &out->long_s) &&
             (!rr || (json_num(root, "rounds", &r) && r == (double)(int)r && r >= 1 && r <= 12));
        out->rounds = (int)r;
        json_str(root, "label", out->label, sizeof(out->label));
    }
    cJSON_Delete(root);
    return ok;
}

static int phase_len(const pomo_t *p)
{
    switch (p->phase) {
    case POMO_WORK:  return p->work_s;
    case POMO_BREAK: return p->break_s;
    case POMO_LONG:  return p->long_s;
    default:         return 0;
    }
}

/* Move to the phase after the current one, starting at t. */
static pomo_event_t next_phase(pomo_t *p, int64_t t)
{
    if (p->phase == POMO_WORK) {
        p->phase = p->round >= p->rounds ? POMO_LONG : POMO_BREAK;
    } else if (p->phase == POMO_BREAK) {
        p->phase = POMO_WORK;
        p->round++;
    } else {
        p->phase = POMO_IDLE;
        return POMO_EV_DONE;
    }
    p->ends_at = t + phase_len(p);
    return POMO_EV_PHASE;
}

void pomo_apply(pomo_t *p, const pomo_cmd_t *c, int64_t now)
{
    switch (c->action) {
    case POMO_START:
        memset(p, 0, sizeof(*p));
        p->phase = POMO_WORK;
        p->round = 1;
        p->rounds = c->rounds;
        p->work_s = c->work_s;
        p->break_s = c->break_s;
        p->long_s = c->long_s;
        p->ends_at = now + c->work_s;
        memcpy(p->label, c->label, sizeof(p->label));
        break;
    case POMO_PAUSE:
        if (pomo_active(p) && !p->paused) {
            p->left_s = pomo_remaining(p, now);
            p->paused = true;
        }
        break;
    case POMO_RESUME:
        if (pomo_active(p) && p->paused) {
            p->ends_at = now + p->left_s;
            p->paused = false;
        }
        break;
    case POMO_SKIP:
        if (pomo_active(p)) {
            p->paused = false;
            next_phase(p, now);
        }
        break;
    case POMO_STOP:
        p->phase = POMO_IDLE;
        p->paused = false;
        break;
    }
}

pomo_event_t pomo_tick(pomo_t *p, int64_t now)
{
    pomo_event_t ev = POMO_EV_NONE;
    while (pomo_active(p) && !p->paused && now >= p->ends_at) {
        ev = next_phase(p, p->ends_at);
        if (ev == POMO_EV_DONE) {
            break;
        }
    }
    return ev;
}

bool pomo_active(const pomo_t *p)
{
    return p->phase != POMO_IDLE;
}

int pomo_remaining(const pomo_t *p, int64_t now)
{
    if (!pomo_active(p)) {
        return 0;
    }
    if (p->paused) {
        return p->left_s;
    }
    int64_t r = p->ends_at - now;
    return r < 0 ? 0 : (int)r;
}

int pomo_progress_pct(const pomo_t *p, int64_t now)
{
    int len = phase_len(p);
    if (len <= 0) {
        return 0;
    }
    return (len - pomo_remaining(p, now)) * 100 / len;
}

cJSON *pomo_to_json(const pomo_t *p, int64_t now)
{
    static const char *const names[] = { "idle", "work", "break", "long_break" };
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "phase", names[p->phase]);
    cJSON_AddNumberToObject(o, "remaining_s", pomo_remaining(p, now));
    cJSON_AddNumberToObject(o, "round", p->round);
    cJSON_AddNumberToObject(o, "rounds", p->rounds);
    cJSON_AddBoolToObject(o, "paused", p->paused);
    cJSON_AddStringToObject(o, "label", p->label);
    cJSON_AddNumberToObject(o, "work_min", p->work_s / 60);
    cJSON_AddNumberToObject(o, "break_min", p->break_s / 60);
    cJSON_AddNumberToObject(o, "long_min", p->long_s / 60);
    return o;
}
