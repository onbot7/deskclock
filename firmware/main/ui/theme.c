#include "theme.h"

#include <stdarg.h>
#include <stdio.h>
#include "config.h"

LV_FONT_DECLARE(hub_44);
LV_FONT_DECLARE(tiny_12);

uint32_t theme_accent(void)
{
    return (uint32_t)g_cfg.accent_rgb & 0xFFFFFF;
}

static lv_style_t s_acc_text, s_acc_bg;
static bool s_styles_ready;

/* hub_44 holds only a-z: a copy that falls back to title_24 so card titles
 * with capitals, digits or Cyrillic still render (smaller) instead of blank. */
LV_FONT_DECLARE(title_24);
static lv_font_t s_hub_font;

const lv_font_t *theme_hub_font(void)
{
    if (!s_hub_font.get_glyph_dsc) {
        s_hub_font = hub_44;
        s_hub_font.fallback = &title_24;
    }
    return &s_hub_font;
}

void theme_init(void)
{
    if (s_styles_ready) {
        return;
    }
    lv_style_init(&s_acc_text);
    lv_style_init(&s_acc_bg);
    s_styles_ready = true;
    theme_apply_accent();
}

void theme_apply_accent(void)
{
    if (!s_styles_ready) {
        return;
    }
    lv_color_t c = lv_color_hex(theme_accent());
    lv_style_set_text_color(&s_acc_text, c);
    lv_style_set_bg_color(&s_acc_bg, c);
    lv_obj_report_style_change(&s_acc_text);
    lv_obj_report_style_change(&s_acc_bg);
}

void theme_accent_text(lv_obj_t *obj)
{
    theme_init();
    lv_obj_remove_local_style_prop(obj, LV_STYLE_TEXT_COLOR, 0);  /* local beats style */
    lv_obj_add_style(obj, &s_acc_text, 0);
}

void theme_accent_bg(lv_obj_t *obj)
{
    theme_init();
    lv_obj_remove_local_style_prop(obj, LV_STYLE_BG_COLOR, 0);
    lv_obj_add_style(obj, &s_acc_bg, 0);
}

void theme_style_screen(lv_obj_t *obj)
{
    lv_obj_remove_style_all(obj);
    lv_obj_set_style_bg_color(obj, theme_color(C_BG), 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(obj, 0, 0);
    lv_obj_set_style_pad_all(obj, 0, 0);
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
}

void theme_style_label(lv_obj_t *label, const lv_font_t *font, uint32_t color)
{
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, theme_color(color), 0);
    lv_obj_set_style_text_letter_space(label, 0, 0);
}

lv_obj_t *theme_line(lv_obj_t *parent, int x, int y, int w, uint32_t color)
{
    lv_obj_t *line = lv_obj_create(parent);
    lv_obj_remove_style_all(line);
    lv_obj_set_pos(line, x, y);
    lv_obj_set_size(line, w, 1);
    lv_obj_set_style_bg_color(line, theme_color(color), 0);
    lv_obj_set_style_bg_opa(line, LV_OPA_COVER, 0);
    lv_obj_clear_flag(line, LV_OBJ_FLAG_SCROLLABLE);
    return line;
}

lv_obj_t *theme_card(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_remove_style_all(c);
    lv_obj_set_pos(c, x, y);
    lv_obj_set_size(c, w, h);
    lv_obj_set_style_bg_color(c, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_10, 0);
    lv_obj_set_style_border_color(c, lv_color_white(), 0);
    lv_obj_set_style_border_opa(c, 56, 0);
    lv_obj_set_style_border_width(c, 1, 0);
    lv_obj_set_style_radius(c, 0, 0);
    lv_obj_clear_flag(c, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return c;
}

lv_obj_t *theme_hub_header(lv_obj_t *parent, const char *title, const char *next)
{
    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_remove_style_all(row);
    lv_obj_set_pos(row, 6, 4);     /* was -8: clipped the ascenders */
    lv_obj_set_size(row, 480, 52);   /* wider than the screen on purpose */
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *t = lv_label_create(row);
    theme_style_label(t, theme_hub_font(), C_TEXT);
    lv_label_set_text(t, title);
    /* child 1 always exists so the caller can retitle it per rotation */
    lv_obj_t *n = lv_label_create(row);
    theme_style_label(n, theme_hub_font(), C_DIM);
    lv_label_set_text(n, next ? next : "");
    lv_obj_align_to(n, t, LV_ALIGN_OUT_RIGHT_TOP, 14, 0);
    return row;
}

lv_obj_t *theme_kicker(lv_obj_t *parent, int x, int y, const char *text)
{
    lv_obj_t *l = lv_label_create(parent);
    theme_style_label(l, &tiny_12, C_ACCENT);
    theme_accent_text(l);
    lv_obj_set_style_text_letter_space(l, 2, 0);
    lv_obj_set_pos(l, x, y);
    lv_label_set_text(l, text);
    return l;
}

void ui_label_fmt(lv_obj_t *label, const char *fmt, ...)
{
    char buf[192];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    lv_label_set_text(label, buf);
}
