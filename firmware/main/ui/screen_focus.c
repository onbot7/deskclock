#include "ui_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "feeds_store.h"

/* Slide 6, "focus": the pomodoro timer the apps start (POST /pomodoro). The
 * clock runs it; this slide shows the phase, the time left, the label and a
 * progress bar. ui.c keeps it on screen while a session runs, drives the ring
 * and lets a pad tap pause/resume. Redraws once a second. */

struct focus_slide {
    lv_obj_t *kicker, *time, *label, *bar, *next, *hint;
    int last_left;
    int last_phase;
    bool last_paused;
};

focus_slide_t *focus_create(lv_obj_t *parent)
{
    focus_slide_t *s = calloc(1, sizeof(*s));
    if (!s) {
        return NULL;
    }
    s->last_left = -1;
    s->kicker = theme_kicker(parent, 12, 62, "");
    s->time = lv_label_create(parent);
    theme_style_label(s->time, &clock_96, C_TEXT);
    lv_obj_set_width(s->time, SCREEN_W);
    lv_obj_set_style_text_align(s->time, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(s->time, 0, 100);
    lv_label_set_text(s->time, "");
    s->label = lv_label_create(parent);
    theme_style_label(s->label, &title_24, C_TEXT);
    lv_obj_set_width(s->label, SCREEN_W - 24);
    lv_obj_set_style_text_align(s->label, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(s->label, LV_LABEL_LONG_DOT);
    lv_obj_set_pos(s->label, 12, 184);
    lv_label_set_text(s->label, "");

    s->bar = lv_bar_create(parent);
    lv_obj_remove_style_all(s->bar);
    lv_obj_set_pos(s->bar, 12, 226);
    lv_obj_set_size(s->bar, SCREEN_W - 24, 6);
    lv_obj_set_style_bg_color(s->bar, lv_color_white(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s->bar, LV_OPA_20, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s->bar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_bar_set_range(s->bar, 0, 100);

    s->next = lv_label_create(parent);
    theme_style_label(s->next, &body_18, C_MUTED);
    lv_obj_set_pos(s->next, 12, 244);
    lv_label_set_text(s->next, "");
    s->hint = lv_label_create(parent);
    theme_style_label(s->hint, &tiny_12, C_DIM);
    lv_obj_set_pos(s->hint, 12, 300);
    lv_label_set_text(s->hint, "tap the pad to pause");
    return s;
}

/* Colour of the current phase: accent while working, green on breaks. */
uint32_t focus_phase_color(const pomo_t *p)
{
    return p->phase == POMO_WORK ? theme_accent() : 0x2ECC71;
}

void focus_update(focus_slide_t *s, const app_state_t *st)
{
    (void)st;
    if (!s) {
        return;
    }
    pomo_t p;
    feeds_pomo_get(&p);
    int64_t now = feeds_now_s();
    int left = pomo_remaining(&p, now);
    if (left == s->last_left && (int)p.phase == s->last_phase && p.paused == s->last_paused) {
        return;
    }
    s->last_left = left;
    s->last_phase = (int)p.phase;
    s->last_paused = p.paused;

    if (!pomo_active(&p)) {
        lv_label_set_text(s->kicker, "DONE");
        lv_label_set_text(s->time, "0:00");
        lv_bar_set_value(s->bar, 100, LV_ANIM_OFF);
        lv_label_set_text(s->next, "");
        return;
    }
    static const char *const names[] = { "", "WORK", "BREAK", "LONG BREAK" };
    ui_label_fmt(s->kicker, "%s \xC2\xB7 ROUND %d OF %d%s", names[p.phase], p.round, p.rounds,
                          p.paused ? " \xC2\xB7 PAUSED" : "");
    ui_label_fmt(s->time, "%d:%02d", left / 60, left % 60);
    lv_obj_set_style_text_opa(s->time, p.paused ? LV_OPA_50 : LV_OPA_COVER, 0);
    lv_label_set_text(s->label, p.label);
    uint32_t col = focus_phase_color(&p);
    lv_obj_set_style_bg_color(s->bar, theme_color(col), LV_PART_INDICATOR);
    lv_bar_set_value(s->bar, pomo_progress_pct(&p, now), LV_ANIM_OFF);
    if (p.phase == POMO_WORK) {
        bool last = p.round >= p.rounds;
        ui_label_fmt(s->next, "next: %s, %d min", last ? "long break" : "break",
                              (last ? p.long_s : p.break_s) / 60);
    } else if (p.phase == POMO_BREAK) {
        ui_label_fmt(s->next, "next: work, %d min", p.work_s / 60);
    } else {
        lv_label_set_text(s->next, "last one, then done");
    }
    lv_label_set_text(s->hint, p.paused ? "tap the pad to resume" : "tap the pad to pause");
}
