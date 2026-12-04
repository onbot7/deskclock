#include "songmap.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* digits -> value; advances *p; false if none */
static bool num(const char **p, uint32_t *v)
{
    char *end;
    unsigned long x = strtoul(*p, &end, 10);
    if (end == *p || x > 0xFFFFFFFFul) {
        return false;
    }
    *v = (uint32_t)x;
    *p = end;
    return true;
}

bool songmap_parse(const char *body, songmap_t *out)
{
    memset(out, 0, sizeof(*out));
    const char *p = body;
    if (strncmp(p, "s=", 2) != 0) {
        return false;
    }
    p += 2;
    while (*p && *p != '&') {
        uint32_t ms, key;
        if (out->nsec >= SONG_MAX_SECTIONS || !num(&p, &ms) || *p++ != ':' || !num(&p, &key) || key > 255 ||
            (out->nsec > 0 && ms < out->sec_ms[out->nsec - 1])) {
            return false;
        }
        out->sec_ms[out->nsec] = ms;
        out->sec_key[out->nsec++] = (uint8_t)key;
        if (*p == ',') {
            p++;
        }
    }
    if (strncmp(p, "&l=", 3) != 0) {
        return false;
    }
    p += 3;
    while (*p && *p != '&') {
        uint32_t ms;
        if (out->nlines >= SONG_MAX_LINES || !num(&p, &ms) ||
            (out->nlines > 0 && ms < out->line_ms[out->nlines - 1])) {
            return false;
        }
        out->line_ms[out->nlines++] = ms;
        if (*p == ',') {
            p++;
        } else if (*p && *p != '&') {
            return false;
        }
    }
    if (strncmp(p, "&b=", 3) == 0) {
        char *end;
        float b = strtof(p + 3, &end);
        if (end == p + 3 || b < 30.0f || b > 260.0f) {
            return false;
        }
        out->bpm = b;
        p = end;
        if (strncmp(p, "&o=", 3) == 0) {
            p += 3;
            if (!num(&p, &out->beat_ofs_ms)) {
                return false;
            }
        }
    }
    return *p == '\0' && out->nsec > 0;
}

static int last_le(const uint32_t *a, int n, uint32_t pos)
{
    int lo = 0, hi = n - 1, r = -1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (a[mid] <= pos) {
            r = mid;
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }
    return r;
}

int songmap_section_at(const songmap_t *m, uint32_t pos_ms)
{
    return last_le(m->sec_ms, m->nsec, pos_ms);
}

int songmap_line_at(const songmap_t *m, uint32_t pos_ms)
{
    return last_le(m->line_ms, m->nlines, pos_ms);
}

bool songmap_beat(float bpm, int64_t phase_ms, int64_t pos_ms, uint32_t *since_ms, uint32_t *period_ms,
                  int32_t *index)
{
    if (!(bpm > 0.0f)) {
        return false;
    }
    double period = 60000.0 / (double)bpm;
    double x = (double)(pos_ms - phase_ms) / period;
    double k = floor(x);
    double since = (x - k) * period;
    *index = (int32_t)k;
    *since_ms = since < 0.0 ? 0 : (uint32_t)since;
    *period_ms = (uint32_t)(period + 0.5);
    return true;
}
