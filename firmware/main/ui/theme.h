#pragma once

#include <stdint.h>
#include "lvgl.h"

/* Metro / Zune HD palette. Pure black base (also the cheapest pixel on the
 * panel to reason about), white primary text, two greys, one accent. */
#define C_BG       0x000000
#define C_TEXT     0xFFFFFF
#define C_MUTED    0x9A9A9A
#define C_DIM      0x5A5A5A
#define C_AMBER    0xFFB020
#define C_GOOD     0x35D07F
#define C_BAD      0xFF4040
#define C_CARD     0x141414
#define C_LINE     0x2E2E2E
/* Runtime-configurable accent (config "accent", default Zune magenta #EC008C). */
#define C_ACCENT   theme_accent()

uint32_t theme_accent(void);

static inline lv_color_t theme_color(uint32_t hex)
{
    return lv_color_hex(hex);
}

void theme_init(void);

/* Live accent: objects styled with these follow every accent change (manual
 * /config "accent" or the colour extracted from the wallpaper) without being
 * rebuilt. theme_apply_accent() re-reads g_cfg.accent_rgb. */
void theme_accent_text(lv_obj_t *obj);
void theme_accent_bg(lv_obj_t *obj);
void theme_apply_accent(void);
void theme_style_screen(lv_obj_t *obj);
void theme_style_label(lv_obj_t *label, const lv_font_t *font, uint32_t color);
/* Use instead of lv_label_set_text_fmt: LVGL 9.3's version frees the text
 * without reverting LONG_DOT dots, then re-applies them at the stale offset
 * past the new (shorter) buffer: a 2-byte heap overrun (".\0") that
 * corrupted the heap on the setup screen. This formats into a buffer and
 * goes through lv_label_set_text, which reverts the dots first. */
void ui_label_fmt(lv_obj_t *label, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
lv_obj_t *theme_line(lv_obj_t *parent, int x, int y, int w, uint32_t color);

/* Smoked translucent card: square corners, white at ~10 % over whatever is
 * behind, 1 px border at ~22 %. No shadow, no blur (both are expensive). */
lv_obj_t *theme_card(lv_obj_t *parent, int x, int y, int w, int h);

/* Zune hub header: oversized lowercase light text that deliberately runs off
 * the right edge of the screen. `next` (may be NULL) is the following hub's
 * name in grey, as Zune HD previews the next pivot. Returns the container so
 * the caller can animate its x for the parallax transition. */
const lv_font_t *theme_hub_font(void);   /* hub_44 + title_24 fallback */
lv_obj_t *theme_hub_header(lv_obj_t *parent, const char *title, const char *next);

/* Small all-caps accent label ("NOW PLAYING", "SEISMIC") used under hubs. */
lv_obj_t *theme_kicker(lv_obj_t *parent, int x, int y, const char *text);
