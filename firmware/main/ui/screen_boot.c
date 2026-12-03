/* Procedural boot animation: a vector clock logo that draws itself in the
 * centre, then "onbot" fades in at the bottom centre (Android-style boot
 * branding). Everything is plain lv_obj rectangles with size/opacity
 * animations - no images, no transforms, no layer buffers, zero flash
 * frames. The LED ring runs its own accelerating chase alongside
 * (led_set_boot_anim). All objects are deleted when boot finishes. */

#include "ui_internal.h"
#include "ui.h"

#include <stdio.h>
#include <stdlib.h>
#include "esp_timer.h"
#include "config.h"
#include <string.h>

#define CX 120
#define CY 136
#define RING_D 104
#define RING_W 5
#define MIN_LEN 36
#define HOUR_LEN 26
#define HAND_W 5

static lv_obj_t *s_root;
static int64_t s_started_us;
static lv_obj_t *s_ring, *s_min, *s_hour, *s_dot, *s_brand, *s_bar, *s_sub, *s_status, *s_icon;

/* The user's logo from littlefs into the heap, only while the boot screen
 * shows (freed in finish_ready). NULL if missing or invalid. */
static const void *load_logo(void)
{
    FILE *f = fopen(BOOT_LOGO_PATH, "rb");
    if (!f) {
        return NULL;
    }
    uint8_t *buf = malloc(BOOT_LOGO_MAX);
    size_t n = buf ? fread(buf, 1, BOOT_LOGO_MAX, f) : 0;
    fclose(f);
    return buf ? media_text_logo_set(buf, n) : NULL;
}

static lv_obj_t *rect(lv_obj_t *parent, uint32_t color)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_style_bg_color(o, theme_color(color), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static void ring_cb(void *var, int32_t v)
{
    /* v = 0..256: diameter grows from 60 % to 100 % and fades in */
    int32_t d = RING_D * 6 / 10 + (RING_D * 4 / 10) * v / 256;
    lv_obj_set_size((lv_obj_t *)var, d, d);
    lv_obj_set_style_opa((lv_obj_t *)var, (lv_opa_t)(v > 255 ? 255 : v), 0);
}

static void min_cb(void *var, int32_t v)
{
    lv_obj_set_height((lv_obj_t *)var, v);
    lv_obj_set_y((lv_obj_t *)var, CY - v + HAND_W / 2);
}

static void hour_cb(void *var, int32_t v)
{
    lv_obj_set_width((lv_obj_t *)var, v);
}

static void opa_cb(void *var, int32_t v)
{
    lv_obj_set_style_opa((lv_obj_t *)var, (lv_opa_t)v, 0);
}

static void bar_cb(void *var, int32_t v)
{
    /* Metro indeterminate progress: a short accent segment sliding across */
    lv_obj_set_x((lv_obj_t *)var, v);
}

static void anim(lv_obj_t *obj, lv_anim_exec_xcb_t cb, int32_t from, int32_t to,
                 uint32_t delay, uint32_t time, lv_anim_path_cb_t path)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, obj);
    lv_anim_set_exec_cb(&a, cb);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_delay(&a, delay);
    lv_anim_set_duration(&a, time);
    lv_anim_set_path_cb(&a, path ? path : lv_anim_path_ease_out);
    lv_anim_start(&a);
}

void boot_create(lv_obj_t *parent)
{
    s_started_us = esp_timer_get_time();
    s_root = lv_obj_create(parent);
    theme_style_screen(s_root);
    lv_obj_set_size(s_root, SCREEN_W, SCREEN_H);

    /* Customisable from the apps (config boot_*): background, text and logo
     * colour, the big text, a subtitle, and the logo (animated clock, none
     * or one icon). */
    uint32_t fg = (uint32_t)g_cfg.boot_fg & 0xFFFFFF;
    bool on_accent = g_cfg.boot_bg == BOOT_BG_ACCENT;
    if (g_cfg.boot_bg == BOOT_BG_ACCENT) {
        theme_accent_bg(s_root);
    } else if (g_cfg.boot_bg >= 0) {
        lv_obj_set_style_bg_color(s_root, theme_color((uint32_t)g_cfg.boot_bg), 0);
    }
    if (g_cfg.boot_bg == BOOT_BG_WALLPAPER) {
        backdrop_attach(s_root);
    }
    bool logo = strcmp(g_cfg.boot_icon, "clock") == 0;
    bool none = strcmp(g_cfg.boot_icon, "none") == 0;

    s_ring = lv_obj_create(s_root);
    lv_obj_remove_style_all(s_ring);
    lv_obj_set_style_radius(s_ring, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_color(s_ring, theme_color(fg), 0);
    lv_obj_set_style_border_width(s_ring, RING_W, 0);
    lv_obj_set_style_border_opa(s_ring, LV_OPA_COVER, 0);
    lv_obj_set_style_opa(s_ring, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(s_ring, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    /* centre-aligned so it stays centred on (CX, CY) while it grows */
    lv_obj_align(s_ring, LV_ALIGN_CENTER, CX - SCREEN_W / 2, CY - SCREEN_H / 2);

    s_min = rect(s_root, fg);
    lv_obj_set_pos(s_min, CX - HAND_W / 2, CY);
    lv_obj_set_size(s_min, HAND_W, 0);

    s_hour = rect(s_root, fg);
    lv_obj_set_pos(s_hour, CX - HAND_W / 2, CY - HAND_W / 2);
    lv_obj_set_size(s_hour, 0, HAND_W);

    s_dot = rect(s_root, C_ACCENT);
    lv_obj_remove_local_style_prop(s_dot, LV_STYLE_BG_COLOR, 0);
    if (on_accent) {
        lv_obj_set_style_bg_color(s_dot, theme_color(fg), 0);   /* accent on accent would vanish */
    } else {
        theme_accent_bg(s_dot);
    }
    lv_obj_set_style_radius(s_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_size(s_dot, 11, 11);
    lv_obj_set_pos(s_dot, CX - 5, CY - 5);
    lv_obj_set_style_opa(s_dot, LV_OPA_TRANSP, 0);
    if (!logo) {
        lv_obj_add_flag(s_ring, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_min, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_hour, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_dot, LV_OBJ_FLAG_HIDDEN);
    }

    /* a single icon, or the user's own logo (POST /boot/logo, drawn on the
     * phone from an SVG/PNG, tinted with the text colour), instead of the
     * animated clock */
    const void *own = strcmp(g_cfg.boot_icon, "logo") == 0 ? load_logo() : NULL;
    if (own) {
        s_icon = lv_image_create(s_root);
        lv_image_set_src(s_icon, own);
        lv_obj_set_style_image_recolor(s_icon, theme_color(fg), 0);
        lv_obj_set_style_image_recolor_opa(s_icon, LV_OPA_COVER, 0);
    } else {
        s_icon = lv_label_create(s_root);
        theme_style_label(s_icon, &icon_48, fg);
        lv_label_set_text(s_icon, logo || none || strcmp(g_cfg.boot_icon, "logo") == 0 ? "" : g_cfg.boot_icon);
    }
    lv_obj_align(s_icon, LV_ALIGN_CENTER, CX - SCREEN_W / 2, CY - SCREEN_H / 2);
    lv_obj_set_style_opa(s_icon, LV_OPA_TRANSP, 0);

    s_brand = lv_label_create(s_root);
    theme_style_label(s_brand, &title_24, fg);
    lv_obj_set_style_text_letter_space(s_brand, 3, 0);
    lv_label_set_text(s_brand, g_cfg.boot_text);
    /* without a logo the text takes the middle of the screen */
    lv_obj_align(s_brand, LV_ALIGN_BOTTOM_MID, 0, none ? -(SCREEN_H / 2 - 12) : -40);
    lv_obj_set_style_opa(s_brand, LV_OPA_TRANSP, 0);

    s_sub = lv_label_create(s_root);
    theme_style_label(s_sub, &small_14, fg);
    lv_label_set_text(s_sub, g_cfg.boot_sub);
    lv_obj_align_to(s_sub, s_brand, LV_ALIGN_OUT_BOTTOM_MID, 0, 2);
    lv_obj_set_style_opa(s_sub, LV_OPA_TRANSP, 0);

    /* what the clock is waiting for: Wi-Fi, time, weather (boot_set_status) */
    s_status = lv_label_create(s_root);
    theme_style_label(s_status, &tiny_12, fg);
    lv_label_set_text(s_status, "");
    lv_obj_set_width(s_status, SCREEN_W);
    lv_obj_set_style_text_align(s_status, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(s_status, 0, SCREEN_H - 104);
    lv_obj_set_style_opa(s_status, LV_OPA_TRANSP, 0);

    /* thin progress track above the text */
    s_bar = rect(s_root, C_ACCENT);
    lv_obj_remove_local_style_prop(s_bar, LV_STYLE_BG_COLOR, 0);
    if (on_accent) {
        lv_obj_set_style_bg_color(s_bar, theme_color(fg), 0);
    } else {
        theme_accent_bg(s_bar);
    }
    lv_obj_set_size(s_bar, 36, 2);
    lv_obj_set_pos(s_bar, -36, SCREEN_H - 82);
    lv_obj_set_style_opa(s_bar, LV_OPA_TRANSP, 0);

    anim(s_ring, ring_cb, 0, 256, 0, 520, lv_anim_path_ease_out);
    anim(s_min, min_cb, 0, MIN_LEN, 320, 420, lv_anim_path_ease_out);
    anim(s_hour, hour_cb, 0, HOUR_LEN, 520, 380, lv_anim_path_ease_out);
    anim(s_dot, opa_cb, 0, 255, 860, 160, lv_anim_path_linear);
    anim(s_icon, opa_cb, 0, 255, 200, 700, lv_anim_path_ease_in_out);
    anim(s_brand, opa_cb, 0, 255, 950, 650, lv_anim_path_ease_in_out);
    anim(s_sub, opa_cb, 0, 200, 1150, 650, lv_anim_path_ease_in_out);
    anim(s_status, opa_cb, 0, 150, 1600, 400, lv_anim_path_linear);
    anim(s_bar, opa_cb, 0, 255, 1300, 300, lv_anim_path_linear);

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_bar);
    lv_anim_set_exec_cb(&a, bar_cb);
    lv_anim_set_values(&a, -36, SCREEN_W);
    lv_anim_set_delay(&a, 1300);
    lv_anim_set_duration(&a, 1100);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_start(&a);
}

void boot_set_status(const char *text)
{
    if (s_status && strcmp(lv_label_get_text(s_status), text) != 0) {
        lv_label_set_text(s_status, text);
    }
}

bool boot_active(void)
{
    return s_root != NULL;
}

int boot_elapsed_ms(void)
{
    return s_root ? (int)((esp_timer_get_time() - s_started_us) / 1000) : -1;
}

static void finish_ready(lv_anim_t *a)
{
    lv_obj_t *root = (lv_obj_t *)a->var;
    lv_anim_delete(s_bar, NULL);
    lv_obj_delete(root);
    media_text_logo_free();
    s_root = s_ring = s_min = s_hour = s_dot = s_brand = s_bar = s_sub = s_status = s_icon = NULL;
}

void boot_finish(void)
{
    if (!s_root || lv_anim_get(s_root, opa_cb)) {
        return;
    }
    lv_obj_move_foreground(s_root);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_root);
    lv_anim_set_exec_cb(&a, opa_cb);
    lv_anim_set_values(&a, 255, 0);
    lv_anim_set_duration(&a, 320);
    lv_anim_set_ready_cb(&a, finish_ready);
    lv_anim_start(&a);
}
