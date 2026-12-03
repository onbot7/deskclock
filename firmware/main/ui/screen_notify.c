#include "ui_internal.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_timer.h"
#include "wifi.h"

/* Slide 7, "notifications": the three most recent phone notifications as a
 * Zune list (accent "APP · 5 MIN AGO", white title, grey body). The app posts
 * them to /notify with its allowlist applied; app_state keeps a ring of 5. */

#define ROWS 3

struct notify_slide {
    chrome_t chrome;
    lv_obj_t *meta[ROWS];
    lv_obj_t *title[ROWS];
    lv_obj_t *text[ROWS];
    lv_obj_t *empty;
};

static lv_obj_t *mk(lv_obj_t *parent, int y, const lv_font_t *f, uint32_t col)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, "");
    lv_obj_set_pos(l, 12, y);
    lv_obj_set_width(l, SCREEN_W - 24);
    lv_label_set_long_mode(l, LV_LABEL_LONG_SCROLL_CIRCULAR);
    theme_style_label(l, f, col);
    return l;
}

notify_slide_t *notify_create(lv_obj_t *parent)
{
    notify_slide_t *s = calloc(1, sizeof(*s));
    if (!s) {
        return NULL;
    }
    /* row 0 is the newest and gets the big title */
    static const int y0[ROWS] = { 56, 146, 222 };
    for (int i = 0; i < ROWS; i++) {
        s->meta[i] = mk(parent, y0[i], &tiny_12, C_ACCENT);
        theme_accent_text(s->meta[i]);
        lv_obj_set_style_text_letter_space(s->meta[i], 1, 0);
        s->title[i] = mk(parent, y0[i] + 15, i == 0 ? &title_24 : &body_18, C_TEXT);
        s->text[i] = mk(parent, y0[i] + (i == 0 ? 44 : 38), &small_14, C_MUTED);
    }
    /* the newest body may wrap to two lines */
    lv_label_set_long_mode(s->text[0], LV_LABEL_LONG_DOT);
    lv_obj_set_height(s->text[0], 36);

    s->empty = mk(parent, 70, &body_18, C_MUTED);
    lv_label_set_text(s->empty, "no notifications yet");

    chrome_create(parent, &s->chrome, CHROME_NONE);
    return s;
}

static void meta_text(char *buf, size_t len, const notify_info_t *n, int64_t now)
{
    char app[24];
    size_t i = 0;
    const char *src = n->app[0] ? n->app : "notification";
    for (; src[i] && i + 1 < sizeof(app); i++) {
        app[i] = (char)toupper((unsigned char)src[i]);
    }
    app[i] = '\0';
    int64_t age = n->ts > 0 ? (now - n->ts) / 1000000 : 0;
    if (age < 60) {
        snprintf(buf, len, "%s \xC2\xB7 NOW", app);
    } else if (age < 3600) {
        snprintf(buf, len, "%s \xC2\xB7 %lld MIN AGO", app, (long long)(age / 60));
    } else if (age < 86400) {
        snprintf(buf, len, "%s \xC2\xB7 %lld H AGO", app, (long long)(age / 3600));
    } else {
        snprintf(buf, len, "%s \xC2\xB7 %lld D AGO", app, (long long)(age / 86400));
    }
}

void notify_update(notify_slide_t *s, const app_state_t *st)
{
    if (!s) {
        return;
    }
    int64_t now = esp_timer_get_time();
    int shown = 0;
    for (int i = 0; i < ROWS; i++) {
        const notify_info_t *n = app_state_notify_at(st, i);
        lv_obj_t *objs[3] = { s->meta[i], s->title[i], s->text[i] };
        for (int k = 0; k < 3; k++) {
            if (n) lv_obj_clear_flag(objs[k], LV_OBJ_FLAG_HIDDEN);
            else lv_obj_add_flag(objs[k], LV_OBJ_FLAG_HIDDEN);
        }
        if (!n) continue;
        shown++;
        char meta[64];
        meta_text(meta, sizeof(meta), n, now);
        lv_label_set_text(s->meta[i], meta);
        lv_label_set_text(s->title[i], n->title[0] ? n->title : "(no title)");
        lv_label_set_text(s->text[i], n->text);
    }
    if (shown) lv_obj_add_flag(s->empty, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_clear_flag(s->empty, LV_OBJ_FLAG_HIDDEN);

    const notify_info_t *newest = app_state_notify_at(st, 0);
    chrome_update(&s->chrome, "notify", newest ? newest->ts : 0, wifi_rssi(),
                  st->net == NET_ONLINE);
}
