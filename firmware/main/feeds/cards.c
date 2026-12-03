#include "cards.h"

#include <string.h>
#include "feeds_util.h"

/* The glyphs icon_24 actually contains (tools/gen_fonts.sh). */
static const char *const k_icons[] = {
    "☀", "☽", "☾", "☁", "☂", "☃", "⚡", "☔",
    "❄", "☈", "♥", "♪", "✉",
};

static bool int_in(const cJSON *o, const char *key, int lo, int hi, int *out)
{
    double v;
    if (!json_num(o, key, &v) || v != (double)(int)v || v < lo || v > hi) {
        return false;
    }
    *out = (int)v;
    return true;
}

static bool str_enum(const cJSON *o, const char *key, const char *const *names, int n, uint8_t *out)
{
    char buf[16];
    if (!json_str(o, key, buf, sizeof(buf))) {
        return false;
    }
    for (int i = 0; i < n; i++) {
        if (strcmp(buf, names[i]) == 0) {
            *out = (uint8_t)i;
            return true;
        }
    }
    return false;
}

static bool parse_message(const cJSON *o, card_t *c)
{
    static const char *const sizes[] = { "small", "medium", "large" };
    static const char *const aligns[] = { "left", "center" };
    if (!json_str(o, "text", c->msg.text, sizeof(c->msg.text)) || c->msg.text[0] == '\0' ||
        !str_enum(o, "size", sizes, 3, &c->msg.size) ||
        !str_enum(o, "align", aligns, 2, &c->msg.align)) {
        return false;
    }
    json_str(o, "footer", c->msg.footer, sizeof(c->msg.footer));
    char icon[16] = "";
    json_str(o, "icon", icon, sizeof(icon));
    if (icon[0]) {
        bool known = false;
        for (size_t i = 0; i < sizeof(k_icons) / sizeof(k_icons[0]); i++) {
            known |= strcmp(icon, k_icons[i]) == 0;
        }
        if (!known) {
            return false;
        }
        strcpy(c->msg.icon, icon);
    }
    double rx;
    if (json_num(o, "received", &rx) && rx > 0) {
        c->msg.received = (int64_t)rx;
    }
    return true;
}

static bool parse_stocks(const cJSON *o, card_t *c)
{
    const cJSON *syms = cJSON_GetObjectItemCaseSensitive(o, "symbols");
    int n = cJSON_GetArraySize(syms);
    if (!cJSON_IsArray(syms) || n < 1 || n > CARD_SYM_MAX) {
        return false;
    }
    const cJSON *it;
    cJSON_ArrayForEach(it, syms) {
        if (!cJSON_IsString(it) || !it->valuestring[0] || strlen(it->valuestring) >= sizeof(c->stk.sym[0])) {
            return false;
        }
        strcpy(c->stk.sym[c->stk.nsym++], it->valuestring);
    }
    int refresh = 5;
    const cJSON *rf = cJSON_GetObjectItemCaseSensitive(o, "refresh");
    if (rf && !int_in(o, "refresh", 1, 60, &refresh)) {
        return false;
    }
    c->stk.refresh_min = (uint8_t)refresh;
    c->stk.redgreen = !cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(o, "redgreen"));
    const cJSON *alerts = cJSON_GetObjectItemCaseSensitive(o, "alerts");
    for (int i = 0; i < c->stk.nsym; i++) {
        const cJSON *a = cJSON_GetObjectItemCaseSensitive(alerts, c->stk.sym[i]);
        double v;
        if (a && json_num(a, "above", &v) && v > 0) {
            c->stk.above[i] = (float)v;
        }
        if (a && json_num(a, "below", &v) && v > 0) {
            c->stk.below[i] = (float)v;
        }
    }
    return true;
}

static bool parse_card(const cJSON *o, card_t *c)
{
    static const char *const types[] = { "message", "stocks" };
    int days, from, to, dwell, color;
    memset(c, 0, sizeof(*c));
    if (!str_enum(o, "type", types, 2, &c->type) ||
        !int_in(o, "days", 1, 127, &days) ||
        !int_in(o, "from", 0, 23, &from) || !int_in(o, "to", 0, 23, &to) ||
        !int_in(o, "dwell", 3, 120, &dwell) ||
        !int_in(o, "color", -1, 0xFFFFFF, &color)) {
        return false;
    }
    c->enabled = !cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(o, "enabled"));
    c->wall_bg = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(o, "wall_bg"));
    c->days = (uint8_t)days;
    c->from_h = (uint8_t)from;
    c->to_h = (uint8_t)to;
    c->dwell_s = (uint16_t)dwell;
    c->color = color;
    json_str(o, "led", c->led, sizeof(c->led));
    if (!json_str(o, "title", c->title, sizeof(c->title)) || !c->title[0]) {
        strcpy(c->title, c->type == CARD_STOCKS ? "markets" : "note");
    }
    return c->type == CARD_STOCKS ? parse_stocks(o, c) : parse_message(o, c);
}

int cards_parse(const char *json, card_t *out, int max, int *popup)
{
    *popup = -1;
    cJSON *root = cJSON_Parse(json);
    if (!root) {
        return -1;
    }
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(root, "cards");
    int n = -1;
    if (cJSON_IsArray(arr) && cJSON_GetArraySize(arr) <= max) {
        n = 0;
        const cJSON *it;
        cJSON_ArrayForEach(it, arr) {
            if (!parse_card(it, &out[n])) {
                n = -1;
                break;
            }
            n++;
        }
    }
    if (n >= 0 && cJSON_GetObjectItemCaseSensitive(root, "popup") &&
        !int_in(root, "popup", 0, n - 1, popup)) {
        n = -1;
        *popup = -1;
    }
    cJSON_Delete(root);
    return n;
}

bool card_visible(const card_t *c, int weekday_mon0, int hour)
{
    if (!c->enabled || weekday_mon0 < 0 || weekday_mon0 > 6 || !(c->days & (1u << weekday_mon0))) {
        return false;
    }
    if (c->from_h == c->to_h) {
        return true;
    }
    if (c->from_h < c->to_h) {
        return hour >= c->from_h && hour < c->to_h;
    }
    return hour >= c->from_h || hour < c->to_h;     /* wraps midnight */
}

cJSON *cards_to_json(const card_t *c, int n)
{
    static const char *const sizes[] = { "small", "medium", "large" };
    cJSON *root = cJSON_CreateObject();
    cJSON *arr = cJSON_AddArrayToObject(root, "cards");
    for (int i = 0; i < n; i++) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddBoolToObject(o, "enabled", c[i].enabled);
        cJSON_AddStringToObject(o, "type", c[i].type == CARD_STOCKS ? "stocks" : "message");
        cJSON_AddStringToObject(o, "title", c[i].title);
        cJSON_AddNumberToObject(o, "days", c[i].days);
        cJSON_AddNumberToObject(o, "from", c[i].from_h);
        cJSON_AddNumberToObject(o, "to", c[i].to_h);
        cJSON_AddNumberToObject(o, "dwell", c[i].dwell_s);
        cJSON_AddStringToObject(o, "led", c[i].led);
        cJSON_AddNumberToObject(o, "color", c[i].color);
        cJSON_AddBoolToObject(o, "wall_bg", c[i].wall_bg);
        if (c[i].type == CARD_STOCKS) {
            cJSON *syms = cJSON_AddArrayToObject(o, "symbols");
            cJSON *alerts = cJSON_AddObjectToObject(o, "alerts");
            for (int k = 0; k < c[i].stk.nsym; k++) {
                cJSON_AddItemToArray(syms, cJSON_CreateString(c[i].stk.sym[k]));
                if (c[i].stk.above[k] > 0 || c[i].stk.below[k] > 0) {
                    cJSON *a = cJSON_AddObjectToObject(alerts, c[i].stk.sym[k]);
                    if (c[i].stk.above[k] > 0) cJSON_AddNumberToObject(a, "above", c[i].stk.above[k]);
                    if (c[i].stk.below[k] > 0) cJSON_AddNumberToObject(a, "below", c[i].stk.below[k]);
                }
            }
            cJSON_AddBoolToObject(o, "redgreen", c[i].stk.redgreen);
            cJSON_AddNumberToObject(o, "refresh", c[i].stk.refresh_min);
        } else {
            cJSON_AddStringToObject(o, "text", c[i].msg.text);
            cJSON_AddStringToObject(o, "footer", c[i].msg.footer);
            cJSON_AddStringToObject(o, "size", sizes[c[i].msg.size % 3]);
            cJSON_AddStringToObject(o, "align", c[i].msg.align ? "center" : "left");
            cJSON_AddStringToObject(o, "icon", c[i].msg.icon);
            cJSON_AddNumberToObject(o, "received", (double)c[i].msg.received);
        }
        cJSON_AddItemToArray(arr, o);
    }
    return root;
}
