#include "ui_internal.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include "esp_timer.h"
#include "config.h"
#include "time_sync.h"
#include "wallpaper.h"
#include "wall_tone.h"
#include "wifi.h"

/* Slide 1: Windows Phone 8.1 lock screen. Nothing on the wallpaper but a
 * tiny status row, a huge thin "11:21" lower-left, "Sunday" / "April 13",
 * a one-line detail status, and notification counters bottom-right.
 *
 * Legibility on any wallpaper: wall_tone measures the brightness behind each
 * block when the wallpaper changes. Each label has a twin drawn 1-2 px
 * offset in the opposite tone (a hard drop shadow); bright regions switch
 * the block to dark text, and the shadow strength follows the brightness.
 * The same analysis supplies the Material-You-style accent. */

typedef struct {
    lv_obj_t *sh;      /* shadow twin, drawn first */
    lv_obj_t *fg;
} tlabel_t;

struct clock_slide {
    lv_obj_t *art;
    uint32_t last_gen;
    lv_obj_t *bars[3];
    lv_obj_t *bang;
    tlabel_t time, day, date, detail, mail_n;
    tlabel_t note, mail;
    char last_time[16], last_day[16], last_date[24], last_detail[96];
    wall_tone_t tone;
};

static tlabel_t tl(lv_obj_t *parent, int x, int y, const lv_font_t *f, int off)
{
    tlabel_t t;
    t.sh = lv_label_create(parent);
    t.fg = lv_label_create(parent);
    lv_label_set_text(t.sh, "");
    lv_label_set_text(t.fg, "");
    lv_obj_set_pos(t.sh, x + off, y + off);
    lv_obj_set_pos(t.fg, x, y);
    theme_style_label(t.sh, f, 0x000000);
    theme_style_label(t.fg, f, C_TEXT);
    return t;
}

static void tl_text(tlabel_t *t, const char *s)
{
    lv_label_set_text(t->sh, s);
    lv_label_set_text(t->fg, s);
}

static void tl_width(tlabel_t *t, int w)
{
    lv_obj_set_width(t->sh, w);
    lv_obj_set_width(t->fg, w);
    lv_label_set_long_mode(t->sh, LV_LABEL_LONG_CLIP);
    lv_label_set_long_mode(t->fg, LV_LABEL_LONG_CLIP);
}

static void tl_hide(tlabel_t *t, bool hide)
{
    if (hide) {
        lv_obj_add_flag(t->sh, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(t->fg, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_clear_flag(t->sh, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(t->fg, LV_OBJ_FLAG_HIDDEN);
    }
}

/* Pick text + shadow for a block from the mean brightness behind it. */
static void tone_apply(tlabel_t *t, uint8_t luma, bool have_wall)
{
    bool dark = have_wall && luma > 170;
    lv_obj_set_style_text_color(t->fg, lv_color_hex(dark ? 0x101010 : 0xFFFFFF), 0);
    lv_obj_set_style_text_color(t->sh, lv_color_hex(dark ? 0xFFFFFF : 0x000000), 0);
    int opa;
    if (!have_wall) {
        opa = 0;
    } else if (dark) {
        opa = 110;
    } else {
        opa = 70 + (luma > 40 ? (luma - 40) * 140 / 130 : 0);   /* 70..210 */
        if (opa > 210) opa = 210;
    }
    lv_obj_set_style_text_opa(t->sh, (lv_opa_t)opa, 0);
}

clock_slide_t *clock_create(lv_obj_t *parent)
{
    clock_slide_t *s = calloc(1, sizeof(*s));
    if (!s) {
        return NULL;
    }
    /* No wallpaper: flat near-black (gradients band on this 16-bit panel). */
    lv_obj_set_style_bg_color(parent, theme_color(0x0B0B10), 0);
    lv_obj_set_style_bg_grad_dir(parent, LV_GRAD_DIR_NONE, 0);

    s->art = lv_image_create(parent);
    lv_obj_set_pos(s->art, 0, 0);
    lv_obj_set_size(s->art, SCREEN_W, SCREEN_H);
    lv_obj_add_flag(s->art, LV_OBJ_FLAG_HIDDEN);

    /* status row: signal bars top-left like WP8 */
    static const int hs[3] = { 5, 8, 11 };
    for (int i = 0; i < 3; i++) {
        s->bars[i] = lv_obj_create(parent);
        lv_obj_remove_style_all(s->bars[i]);
        lv_obj_set_pos(s->bars[i], 8 + i * 5, 15 - hs[i]);
        lv_obj_set_size(s->bars[i], 3, hs[i]);
        lv_obj_set_style_bg_opa(s->bars[i], LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(s->bars[i], lv_color_white(), 0);
    }
    s->bang = lv_label_create(parent);
    lv_label_set_text(s->bang, "offline");
    lv_obj_set_pos(s->bang, 26, 2);
    theme_style_label(s->bang, &tiny_12, C_TEXT);
    lv_obj_add_flag(s->bang, LV_OBJ_FLAG_HIDDEN);

    s->time = tl(parent, 2, 140, &clock_96, 2);
    s->day = tl(parent, 10, 236, &date_26, 1);
    s->date = tl(parent, 10, 264, &date_26, 1);
    s->detail = tl(parent, 10, 296, &small_14, 1);
    tl_width(&s->detail, 150);

    /* counters bottom-right: note while playing, envelope + count */
    s->note = tl(parent, 150, 288, &icon_24, 1);
    tl_text(&s->note, "\xE2\x99\xAA");
    s->mail = tl(parent, 180, 288, &icon_24, 1);
    tl_text(&s->mail, "\xE2\x9C\x89");
    s->mail_n = tl(parent, 208, 290, &date_26, 1);
    return s;
}

static void retone(clock_slide_t *s, bool have_wall)
{
    const uint8_t *L = s->tone.luma;
    tone_apply(&s->time, L[WT_TIME], have_wall);
    tone_apply(&s->day, L[WT_DATE], have_wall);
    tone_apply(&s->date, L[WT_DATE], have_wall);
    tone_apply(&s->detail, L[WT_DATE], have_wall);
    tone_apply(&s->note, L[WT_ICONS], have_wall);
    tone_apply(&s->mail, L[WT_ICONS], have_wall);
    tone_apply(&s->mail_n, L[WT_ICONS], have_wall);
    lv_color_t st = lv_color_hex(have_wall && L[WT_STATUS] > 170 ? 0x101010 : 0xFFFFFF);
    for (int i = 0; i < 3; i++) {
        lv_obj_set_style_bg_color(s->bars[i], st, 0);
    }
    lv_obj_set_style_text_color(s->bang, st, 0);
}

void clock_update(clock_slide_t *s, const app_state_t *st)
{
    if (!s) {
        return;
    }

    /* wallpaper changed: map it, analyse it, adapt text + accent */
    uint32_t gen = wallpaper_generation();
    if (gen != s->last_gen) {
        s->last_gen = gen;
        const lv_image_dsc_t *dsc = wallpaper_image(g_cfg.wallpaper_index);
        bool have = !wallpaper_uploading() && dsc && dsc->data &&
                    dsc->header.w == SCREEN_W && dsc->header.h == SCREEN_H;
        if (have) {
            lv_image_set_src(s->art, dsc);
            lv_obj_clear_flag(s->art, LV_OBJ_FLAG_HIDDEN);
            wall_tone_analyze((const uint16_t *)dsc->data, SCREEN_W, SCREEN_H, &s->tone);
        } else {
            lv_image_set_src(s->art, NULL);
            lv_obj_add_flag(s->art, LV_OBJ_FLAG_HIDDEN);
            memset(&s->tone, 0, sizeof(s->tone));
        }
        retone(s, have);
    }
    /* auto accent (also re-applied when the user switches auto back on) */
    if (g_cfg.accent_auto && s->tone.accent_ok && g_cfg.accent_rgb != (int)s->tone.accent) {
        g_cfg.accent_rgb = (int)s->tone.accent;   /* ui.c restyles within 1 s */
    }

    struct tm tm;
    time_get_local(&tm);
    bool synced = time_is_synced();

    int h12 = tm.tm_hour % 12;
    if (h12 == 0) h12 = 12;
    char t[16];
    if (synced) snprintf(t, sizeof(t), "%d:%02d", h12, tm.tm_min);
    else snprintf(t, sizeof(t), "--:--");
    if (strcmp(t, s->last_time) != 0) {
        snprintf(s->last_time, sizeof(s->last_time), "%s", t);
        tl_text(&s->time, t);
    }

    char day[16], date[24];
    if (synced) {
        strftime(day, sizeof(day), "%A", &tm);
        strftime(date, sizeof(date), "%B %e", &tm);
        char *dbl = strstr(date, "  ");
        if (dbl) memmove(dbl, dbl + 1, strlen(dbl));
    } else {
        snprintf(day, sizeof(day), "Hello");
        snprintf(date, sizeof(date), "syncing time");
    }
    if (strcmp(day, s->last_day) != 0) {
        snprintf(s->last_day, sizeof(s->last_day), "%s", day);
        tl_text(&s->day, day);
    }
    if (strcmp(date, s->last_date) != 0) {
        snprintf(s->last_date, sizeof(s->last_date), "%s", date);
        tl_text(&s->date, date);
    }

    /* WP8 "detailed status" line: weather + air */
    char detail[96] = "";
    if (st->weather.valid) {
        int n = snprintf(detail, sizeof(detail), "%d\xC2\xB0", (int)(st->weather.temp_c + 0.5f));
        if (st->weather.has_aqi && n > 0 && n < (int)sizeof(detail)) {
            snprintf(detail + n, sizeof(detail) - n, " \xC2\xB7 air %d", st->weather.aqi);
        }
    }
    if (strcmp(detail, s->last_detail) != 0) {
        snprintf(s->last_detail, sizeof(s->last_detail), "%s", detail);
        tl_text(&s->detail, detail);
    }

    /* counters */
    int recent = 0;
    int64_t now = esp_timer_get_time();
    for (int i = 0; i < st->notify_count; i++) {
        const notify_info_t *n = app_state_notify_at(st, i);
        if (n && n->ts > 0 && now - n->ts < 3600LL * 1000000) recent++;
    }
    tl_hide(&s->mail, recent == 0);
    tl_hide(&s->mail_n, recent == 0);
    if (recent > 0) {
        char nb[12];
        snprintf(nb, sizeof(nb), "%d", recent);
        tl_text(&s->mail_n, nb);
    }
    tl_hide(&s->note, !(st->media.playing && st->media.title[0]));

    /* status bars: Wi-Fi strength */
    int rssi = wifi_rssi();
    bool online = st->net == NET_ONLINE;
    int lit = !online ? 0 : rssi >= -55 ? 3 : rssi >= -70 ? 2 : rssi >= -80 ? 1 : 0;
    for (int i = 0; i < 3; i++) {
        lv_obj_set_style_bg_opa(s->bars[i], i < lit ? LV_OPA_COVER : LV_OPA_30, 0);
    }
    if (online) lv_obj_add_flag(s->bang, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_clear_flag(s->bang, LV_OBJ_FLAG_HIDDEN);
}

/* Entrance when the slide comes up: time, day, date and detail glide in
 * from 40 px right, 50 ms apart (Metro "turnstile"-style). Only the labels
 * move, so each frame redraws a strip of wallpaper, not the screen. */
static void ex_cb(void *var, int32_t v)
{
    lv_obj_set_x((lv_obj_t *)var, v);
}

static void glide(lv_obj_t *o, int x, uint32_t delay)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_exec_cb(&a, ex_cb);
    lv_anim_set_values(&a, x + 40, x);
    lv_anim_set_delay(&a, delay);
    lv_anim_set_duration(&a, 320);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_early_apply(&a, true);      /* start offset at once, not after the delay */
    lv_anim_start(&a);
}

static void tl_glide(tlabel_t *t, int x, int off, uint32_t delay)
{
    glide(t->sh, x + off, delay);
    glide(t->fg, x, delay);
}

void clock_enter(clock_slide_t *s)
{
    if (!s) {
        return;
    }
    tl_glide(&s->time, 2, 2, 0);
    tl_glide(&s->day, 10, 1, 50);
    tl_glide(&s->date, 10, 1, 90);
    tl_glide(&s->detail, 10, 1, 130);
}
