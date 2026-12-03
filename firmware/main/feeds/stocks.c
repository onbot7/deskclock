#include "stocks.h"

#include <math.h>
#include <stdio.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include "feeds_util.h"

#define SIDE_MAX 16      /* pts arrays read out before the JSON parse */
#define RAW_MAX 512      /* points looked at per array */

typedef struct {
    uint8_t npts;
    float pts[STK_PTS];
} side_t;

/* Keep at most STK_PTS of n points, evenly (every k-th, from the first). */
static void decimate(const float *raw, int n, side_t *out)
{
    int k = n > STK_PTS ? (n + STK_PTS - 1) / STK_PTS : 1;
    out->npts = 0;
    for (int i = 0; i < n && out->npts < STK_PTS; i += k) {
        out->pts[out->npts++] = raw[i];
    }
}

/* Read each "pts":[...] array straight from the text and overwrite it with
 * its index and spaces ("pts":3      ), so cJSON never builds one node per
 * point: 6 quotes x 96 points used to cost ~30 KB of heap on the clock.
 * Returns how many arrays were taken. */
static int take_pts(char *json, side_t *side, float *raw)
{
    int n = 0;
    for (char *p = strstr(json, "\"pts\""); p && n < SIDE_MAX; p = strstr(p + 1, "\"pts\"")) {
        if (p > json && p[-1] == '\\') {
            continue;                   /* inside a string: \"pts\" */
        }
        char *c = p + 5;
        while (*c == ' ' || *c == '\t' || *c == '\r' || *c == '\n') {
            c++;
        }
        if (*c != ':') {
            continue;
        }
        c++;
        while (*c == ' ' || *c == '\t' || *c == '\r' || *c == '\n') {
            c++;
        }
        if (*c != '[') {
            continue;
        }
        char *open = c++;
        int cnt = 0;
        bool ok = true;
        for (;;) {
            while (*c == ' ' || *c == '\t' || *c == '\r' || *c == '\n' || *c == ',') {
                c++;
            }
            if (*c == ']') {
                break;
            }
            if (strncmp(c, "null", 4) == 0) {
                c += 4;                 /* Yahoo sends null for empty intervals */
                continue;
            }
            char *end;
            double v = strtod(c, &end);
            if (end == c) {
                ok = false;             /* not a plain number array: leave it to cJSON */
                break;
            }
            if (isfinite(v) && cnt < RAW_MAX) {
                raw[cnt++] = (float)v;
            }
            c = end;
        }
        if (!ok) {
            continue;
        }
        decimate(raw, cnt, &side[n]);
        /* "[ ... ]" -> "<index>    " */
        size_t len = (size_t)(c - open) + 1;
        memset(open, ' ', len);
        open[0] = (char)('0' + n / 10);
        open[1] = (char)('0' + n % 10);
        if (n < 10) {
            open[0] = (char)('0' + n);
            open[1] = ' ';
        }
        n++;
        p = c;
    }
    return n;
}

int stocks_parse(char *json, stk_quote_t *out, int max)
{
    side_t *side = malloc(sizeof(side_t) * SIDE_MAX + sizeof(float) * RAW_MAX);
    if (!side) {
        return -1;
    }
    int nside = take_pts(json, side, (float *)(side + SIDE_MAX));
    cJSON *root = cJSON_Parse(json);
    if (!root) {
        free(side);
        return -1;
    }
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(root, "quotes");
    if (!cJSON_IsArray(arr)) {
        cJSON_Delete(root);
        free(side);
        return -1;
    }
    int n = 0;
    const cJSON *it;
    cJSON_ArrayForEach(it, arr) {
        if (n >= max) {
            break;
        }
        stk_quote_t q;
        memset(&q, 0, sizeof(q));
        double price, prev, ts = 0;
        if (!json_str(it, "sym", q.sym, sizeof(q.sym)) || !q.sym[0] ||
            !json_num(it, "price", &price) || !json_num(it, "prev", &prev) || prev <= 0) {
            continue;
        }
        json_str(it, "name", q.name, sizeof(q.name));
        json_str(it, "cur", q.cur, sizeof(q.cur));
        json_num(it, "ts", &ts);
        q.price = (float)price;
        q.prev = (float)prev;
        q.ts = (int64_t)ts;

        const cJSON *pts = cJSON_GetObjectItemCaseSensitive(it, "pts");
        if (cJSON_IsNumber(pts) && pts->valueint >= 0 && pts->valueint < nside) {
            q.npts = side[pts->valueint].npts;
            memcpy(q.pts, side[pts->valueint].pts, sizeof(q.pts));
        }
        out[n++] = q;
    }
    cJSON_Delete(root);
    free(side);
    return n;
}

int stocks_alerts(const card_t *c, const stk_quote_t *q, int n)
{
    int mask = 0;
    for (int i = 0; i < c->stk.nsym; i++) {
        for (int k = 0; k < n; k++) {
            if (strcmp(q[k].sym, c->stk.sym[i]) != 0) {
                continue;
            }
            if ((c->stk.above[i] > 0 && q[k].price >= c->stk.above[i]) ||
                (c->stk.below[i] > 0 && q[k].price <= c->stk.below[i])) {
                mask |= 1 << i;
            }
        }
    }
    return mask;
}

const char *stocks_cur_prefix(const char *cur)
{
    if (!strcmp(cur, "USD")) return "$";
    if (!strcmp(cur, "EUR")) return "€";
    if (!strcmp(cur, "INR")) return "₹";
    if (!strcmp(cur, "JPY")) return "¥";
    if (!strcmp(cur, "GBP")) return "£";
    return "";
}

const char *stocks_cur_suffix(const char *cur)
{
    return !strcmp(cur, "GBp") ? "p" : "";
}

void stocks_fmt_number(char *buf, size_t cap, float v, const char *cur)
{
    int decimals = !strcmp(cur, "JPY") ? 0 : 2;
    double scale = decimals ? 100.0 : 1.0;
    long long cents = llround(fabs((double)v) * scale);
    long long whole = cents / (long long)scale;
    char digits[32], grouped[48];
    int len = snprintf(digits, sizeof(digits), "%lld", whole);
    int g = 0;
    for (int i = 0; i < len; i++) {
        if (i > 0 && (len - i) % 3 == 0) {
            grouped[g++] = ',';
        }
        grouped[g++] = digits[i];
    }
    grouped[g] = '\0';
    if (decimals) {
        snprintf(buf, cap, "%s%s.%02lld", v < 0 ? "-" : "", grouped, cents % 100);
    } else {
        snprintf(buf, cap, "%s%s", v < 0 ? "-" : "", grouped);
    }
}

void stocks_fmt_price(char *buf, size_t cap, float v, const char *cur)
{
    char num[48];
    stocks_fmt_number(num, sizeof(num), v, cur);
    const char *pre = stocks_cur_prefix(cur), *suf = stocks_cur_suffix(cur);
    if (!pre[0] && !suf[0] && cur[0]) {
        snprintf(buf, cap, "%s %s", num, cur);
    } else {
        snprintf(buf, cap, "%s%s%s", pre, num, suf);
    }
}
