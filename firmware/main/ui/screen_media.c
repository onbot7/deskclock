#include "ui_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "art.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "feeds_store.h"

/* Slide 3, "music", on the shared dimmed wallpaper.
 *
 *   Normal: hub header, the cover 1:1 at 192x192 (drawn from flash),
 *           the title, then the artist with the time on the right, and a
 *           thin accent progress bar.
 *   Lyrics: when the slide stays up (pad hold, app pin, or "keep music on
 *           screen"), a small cover with title and artist, the current
 *           synced lyric line large and the next one grey.
 *
 * Title, artist and lyric lines are drawn by the phone (any script) and
 * shown through media_text.c; until they arrive, or with no phone, the
 * clock's own fonts draw title and artist (Latin, Cyrillic, accents). */

#define ART_SHOW 192            /* normal view: phone sends covers at exactly this */
#define ART_X ((SCREEN_W - ART_SHOW) / 2)
#define ART_Y 50
#define SMALL 64

struct media_slide {
    lv_obj_t *art;
    lv_obj_t *t_img, *a_img, *l_img, *n_img;   /* phone-drawn lines */
    lv_obj_t *t_box, *a_box;                   /* clip title/artist; marquee inside */
    int t_box_w, a_box_w;
    lv_obj_t *t_lbl, *a_lbl;                   /* fallback fonts */
    lv_obj_t *time;
    lv_obj_t *bar;
    uint32_t art_gen;
    bool lyrics;
    int art_w, art_h;
};

static void hide(lv_obj_t *o, bool h)
{
    if (h) {
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
    }
}

static lv_obj_t *text_img(lv_obj_t *parent, uint32_t color)
{
    lv_obj_t *i = lv_image_create(parent);
    lv_obj_set_style_image_recolor(i, theme_color(color), 0);
    lv_obj_set_style_image_recolor_opa(i, LV_OPA_COVER, 0);
    /* lines are drawn 216 px wide and left-aligned: in a narrower box show
     * the start of the text, not the middle */
    lv_image_set_inner_align(i, LV_IMAGE_ALIGN_TOP_LEFT);
    lv_obj_add_flag(i, LV_OBJ_FLAG_HIDDEN);
    return i;
}

/* A clipping box: the title/artist image inside slides when it is wider */
static lv_obj_t *clip_box(lv_obj_t *parent)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_clear_flag(b, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return b;
}

static void x_cb(void *var, int32_t v)
{
    lv_obj_set_x((lv_obj_t *)var, v);
}

/* Marquee: a line wider than its box glides to its end and back, pausing
 * at each end (30 px/s). Shorter lines just sit at the left. */
static void marquee(lv_obj_t *img, int box_w)
{
    lv_anim_delete(img, x_cb);
    lv_obj_set_x(img, 0);
    const lv_image_dsc_t *d = lv_image_get_src(img);
    int w = d ? (int)d->header.w : 0;
    if (lv_obj_has_flag(img, LV_OBJ_FLAG_HIDDEN) || w <= box_w) {
        return;
    }
    int dist = w - box_w;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, img);
    lv_anim_set_exec_cb(&a, x_cb);
    lv_anim_set_values(&a, 0, -dist);
    lv_anim_set_duration(&a, (uint32_t)dist * 1000 / 30);
    lv_anim_set_delay(&a, 1500);
    lv_anim_set_reverse_duration(&a, (uint32_t)dist * 1000 / 30);
    lv_anim_set_reverse_delay(&a, 1500);
    lv_anim_set_repeat_delay(&a, 1500);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_start(&a);
}

static lv_obj_t *line_label(lv_obj_t *parent, const lv_font_t *f, uint32_t color, int w)
{
    lv_obj_t *l = lv_label_create(parent);
    theme_style_label(l, f, color);
    lv_obj_set_width(l, w);
    lv_obj_set_height(l, lv_font_get_line_height(f));
    lv_label_set_long_mode(l, LV_LABEL_LONG_SCROLL_CIRCULAR);   /* marquee too */
    lv_label_set_text(l, "");
    return l;
}

media_slide_t *media_create(lv_obj_t *parent)
{
    media_slide_t *s = calloc(1, sizeof(*s));
    if (!s) {
        return NULL;
    }
    s->art_gen = UINT32_MAX;
    s->art = lv_image_create(parent);
    lv_image_set_inner_align(s->art, LV_IMAGE_ALIGN_STRETCH);
    lv_obj_add_flag(s->art, LV_OBJ_FLAG_HIDDEN);

    s->t_box = clip_box(parent);
    s->a_box = clip_box(parent);
    s->t_img = text_img(s->t_box, C_TEXT);
    s->a_img = text_img(s->a_box, C_MUTED);
    s->l_img = text_img(parent, C_TEXT);
    s->n_img = text_img(parent, C_MUTED);
    s->t_lbl = line_label(parent, &title_24, C_TEXT, SCREEN_W - 24);
    s->a_lbl = line_label(parent, &body_18, C_MUTED, 136);

    s->time = lv_label_create(parent);
    theme_style_label(s->time, &small_14, C_MUTED);
    lv_obj_set_width(s->time, 84);
    lv_obj_set_style_text_align(s->time, LV_TEXT_ALIGN_RIGHT, 0);
    lv_label_set_text(s->time, "");

    s->bar = lv_bar_create(parent);
    lv_obj_remove_style_all(s->bar);
    lv_obj_set_size(s->bar, SCREEN_W - 24, 3);
    lv_obj_set_style_bg_color(s->bar, lv_color_white(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s->bar, LV_OPA_20, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s->bar, LV_OPA_COVER, LV_PART_INDICATOR);
    return s;
}

/* Lyric change: the new line glides up into place (small area, so it is
 * smooth on the SPI panel); the next line follows a beat later. */
static void y_cb(void *var, int32_t v)
{
    lv_obj_set_y((lv_obj_t *)var, v);
}

static void glide_up(lv_obj_t *o, int y, uint32_t delay)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_exec_cb(&a, y_cb);
    lv_anim_set_values(&a, y + 16, y);
    lv_anim_set_delay(&a, delay);
    lv_anim_set_duration(&a, 280);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_early_apply(&a, true);
    lv_anim_start(&a);
}

/* The phone crops lyric images to the text; centre them in the 112 px box. */
static int lyric_y(void)
{
    int h = media_text_h(TEXT_LYRIC);
    return 128 + (h > 0 && h < TEXT_MAX_H ? (TEXT_MAX_H - h) / 2 : 0);
}

static void fmt_time(char *buf, size_t len, uint32_t ms)
{
    uint32_t sec = ms / 1000;
    snprintf(buf, len, "%u:%02u", (unsigned)(sec / 60), (unsigned)(sec % 60));
}

/* Positions for the two views. Images and their fallback labels share a spot. */
static void layout(media_slide_t *s, bool lyrics)
{
    if (lyrics) {
        /* inner align STRETCH scales the cover to its box */
        lv_obj_set_pos(s->art, 12, 56);
        lv_obj_set_size(s->art, SMALL, SMALL);
        lv_obj_set_pos(s->t_box, 86, 62);
        lv_obj_set_size(s->t_box, SCREEN_W - 98, 28);
        s->t_box_w = SCREEN_W - 98;
        lv_obj_set_pos(s->t_lbl, 86, 60);
        lv_obj_set_width(s->t_lbl, SCREEN_W - 98);
        lv_obj_set_pos(s->a_box, 86, 92);
        lv_obj_set_size(s->a_box, SCREEN_W - 98, 22);
        s->a_box_w = SCREEN_W - 98;
        lv_obj_set_pos(s->a_lbl, 86, 90);
        lv_obj_set_width(s->a_lbl, SCREEN_W - 98);
        /* current line: up to four lines (the phone shrinks long ones to fit) */
        lv_obj_set_pos(s->l_img, 12, lyric_y());
        lv_obj_set_pos(s->n_img, 12, 248);
        lv_obj_set_pos(s->bar, 12, 288);
        lv_obj_set_pos(s->time, SCREEN_W - 96, 294);
    } else {
        /* covers sent at 192 show 1:1 (STRETCH is a no-op); older 216 ones
         * are scaled down */
        lv_obj_set_pos(s->art, ART_X, ART_Y);
        lv_obj_set_size(s->art, ART_SHOW, ART_SHOW);
        lv_obj_set_pos(s->t_box, 12, 250);
        lv_obj_set_size(s->t_box, SCREEN_W - 24, 28);
        s->t_box_w = SCREEN_W - 24;
        lv_obj_set_pos(s->t_lbl, 12, 248);
        lv_obj_set_width(s->t_lbl, SCREEN_W - 24);
        lv_obj_set_pos(s->a_box, 12, 278);
        lv_obj_set_size(s->a_box, 136, 22);
        s->a_box_w = 136;
        lv_obj_set_pos(s->a_lbl, 12, 277);
        lv_obj_set_width(s->a_lbl, 136);
        lv_obj_set_pos(s->bar, 12, 306);
        lv_obj_set_pos(s->time, SCREEN_W - 96, 281);
    }
    hide(s->l_img, !lyrics || !media_text_src(TEXT_LYRIC));
    hide(s->n_img, !lyrics || !media_text_src(TEXT_NEXT));
}

/* Phone image when present, else the label with the clock's fonts. */
static void show_line(lv_obj_t *img, lv_obj_t *lbl, int slot, const char *text)
{
    const void *src = media_text_src(slot);
    if (src) {
        lv_image_set_src(img, src);
        hide(img, false);
        hide(lbl, true);
    } else {
        lv_label_set_text(lbl, text);
        hide(img, true);
        hide(lbl, false);
    }
}

void media_update(media_slide_t *s, const app_state_t *st)
{
    if (!s) {
        return;
    }
    const media_info_t *m = &st->media;

    uint32_t gen = art_generation();
    if (gen != s->art_gen) {
        s->art_gen = gen;
        const lv_image_dsc_t *dsc = art_dsc();
        if (dsc) {
            s->art_w = dsc->header.w;
            s->art_h = dsc->header.h;
            lv_image_set_src(s->art, dsc);   /* re-set: new flash mapping */
            lv_obj_invalidate(s->art);
            hide(s->art, false);
        } else {
            hide(s->art, true);
        }
        s->lyrics = !s->lyrics;              /* force a re-layout below */
    }

    uint32_t changed = media_text_sync();
    bool lyrics = ui_lyrics_view() && media_text_src(TEXT_LYRIC);
    bool view_changed = lyrics != s->lyrics;
    if (view_changed || changed) {
        s->lyrics = lyrics;
        layout(s, lyrics);
    }
    if (changed & (1u << TEXT_LYRIC) && media_text_src(TEXT_LYRIC)) {
        lv_image_set_src(s->l_img, media_text_src(TEXT_LYRIC));
        if (lyrics) {
            glide_up(s->l_img, lyric_y(), 0);
        }
    }
    if (changed & (1u << TEXT_NEXT) && media_text_src(TEXT_NEXT)) {
        lv_image_set_src(s->n_img, media_text_src(TEXT_NEXT));
        if (lyrics) {
            glide_up(s->n_img, 248, 60);
        }
    }
    show_line(s->t_img, s->t_lbl, TEXT_TITLE, m->title[0] ? m->title : "Nothing playing");
    show_line(s->a_img, s->a_lbl, TEXT_ARTIST, m->artist);
    /* (re)start the marquee only when the line or its box changed, so a new
     * lyric line doesn't jerk the title back to its start */
    if (view_changed || (changed & (1u << TEXT_TITLE))) {
        marquee(s->t_img, s->t_box_w);
    }
    if (view_changed || (changed & (1u << TEXT_ARTIST))) {
        marquee(s->a_img, s->a_box_w);
    }

    uint32_t col = m->playing ? theme_accent() : C_MUTED;
    lv_obj_set_style_bg_color(s->bar, theme_color(col), LV_PART_INDICATOR);
    if (m->duration_ms > 1000) {
        uint32_t pos = m->position_ms;
        if (m->playing && m->pos_ts_us > 0) {
            int64_t dt = esp_timer_get_time() - m->pos_ts_us;
            if (dt > 0) {
                pos += (uint32_t)((dt / 1000) * m->rate);
            }
        }
        if (pos > m->duration_ms) {
            pos = m->duration_ms;
        }
        lv_bar_set_range(s->bar, 0, (int32_t)m->duration_ms);
        lv_bar_set_value(s->bar, (int32_t)pos, LV_ANIM_OFF);
        char cur[12], dur[12];
        fmt_time(cur, sizeof(cur), pos);
        fmt_time(dur, sizeof(dur), m->duration_ms);
        if (m->playing) {
            ui_label_fmt(s->time, "%s / %s", cur, dur);
        } else {
            lv_label_set_text(s->time, "paused");
        }
        hide(s->bar, false);
        hide(s->time, false);
    } else {
        hide(s->bar, true);
        hide(s->time, true);
    }
}
