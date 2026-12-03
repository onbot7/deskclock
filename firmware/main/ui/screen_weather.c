#include "ui_internal.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_timer.h"
#include "weather.h"
#include "config.h"

/* WP8 weather-app style, typography only, flat colour (gradients band on the
 * RGB565 panel). One left edge (x 12) for everything:
 *
 *   weather  ...                       hub header (ui.c)
 *   NEW YORK · 8 MIN AGO               accent kicker: g_cfg.city + freshness
 *   19°                         ☀      clock_96 numerals + small degree, icon
 *   clear sky                          title_24
 *   high 27° · low 17° · feels 20°     small_14, 67 %
 *   ─────────────────────────          hairline
 *   WIND      HUMIDITY   AIR           tiny caps, 60 %
 *   9 km/h    85%        ● 167         body_18
 *   07:00  10:00  13:00  16:00         hourly: time, icon, temp
 */

struct weather_slide {
    chrome_t chrome;
    lv_obj_t *loc;
    lv_obj_t *temp;
    lv_obj_t *deg;
    lv_obj_t *icon;
    lv_obj_t *cond;
    lv_obj_t *hilo;
    lv_obj_t *dval[3];
    lv_obj_t *aqi_dot;
    lv_obj_t *hour[4];
    lv_obj_t *hicon[4];
    lv_obj_t *htemp[4];
    lv_obj_t *rain_bar;
};

static lv_obj_t *mk(lv_obj_t *parent, int x, int y, int w,
                    const lv_font_t *font, uint32_t color, lv_text_align_t align)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, "");
    lv_obj_set_pos(l, x, y);
    if (w > 0) lv_obj_set_width(l, w);
    lv_obj_set_style_text_align(l, align, 0);
    theme_style_label(l, font, color);
    return l;
}

weather_slide_t *weather_create(lv_obj_t *parent)
{
    weather_slide_t *s = calloc(1, sizeof(*s));
    if (!s) {
        return NULL;
    }
    s->loc = theme_kicker(parent, 12, 54, "");

    s->temp = mk(parent, 6, 78, 0, &clock_96, C_TEXT, LV_TEXT_ALIGN_LEFT);
    s->deg = mk(parent, 0, 0, 0, &title_24, C_TEXT, LV_TEXT_ALIGN_LEFT);
    lv_label_set_text(s->deg, "\xC2\xB0");
    s->icon = mk(parent, 168, 96, 60, &icon_48, C_TEXT, LV_TEXT_ALIGN_RIGHT);

    s->cond = mk(parent, 12, 166, SCREEN_W - 24, &title_24, C_TEXT, LV_TEXT_ALIGN_LEFT);
    lv_label_set_long_mode(s->cond, LV_LABEL_LONG_SCROLL_CIRCULAR);
    s->hilo = mk(parent, 12, 194, SCREEN_W - 24, &small_14, C_TEXT, LV_TEXT_ALIGN_LEFT);
    lv_obj_set_style_text_opa(s->hilo, 170, 0);

    lv_obj_t *rule = theme_line(parent, 12, 218, SCREEN_W - 24, C_TEXT);
    lv_obj_set_style_bg_opa(rule, 60, 0);

    static const char *const lab[3] = { "WIND", "HUMIDITY", "AIR" };
    for (int i = 0; i < 3; i++) {
        int x = 12 + i * 76;
        lv_obj_t *l = mk(parent, x, 226, 72, &tiny_12, C_TEXT, LV_TEXT_ALIGN_LEFT);
        lv_label_set_text(l, lab[i]);
        lv_obj_set_style_text_letter_space(l, 1, 0);
        lv_obj_set_style_text_opa(l, 150, 0);
        s->dval[i] = mk(parent, x, 240, 72, &body_18, C_TEXT, LV_TEXT_ALIGN_LEFT);
    }
    s->aqi_dot = lv_obj_create(parent);
    lv_obj_remove_style_all(s->aqi_dot);
    lv_obj_set_size(s->aqi_dot, 8, 8);
    lv_obj_set_pos(s->aqi_dot, 164, 247);
    lv_obj_set_style_bg_opa(s->aqi_dot, LV_OPA_COVER, 0);
    lv_obj_add_flag(s->aqi_dot, LV_OBJ_FLAG_HIDDEN);

    /* hourly: four plain columns on the same grid */
    for (int i = 0; i < 4; i++) {
        int x = 12 + i * 57;
        s->hour[i] = mk(parent, x, 270, 56, &tiny_12, C_TEXT, LV_TEXT_ALIGN_LEFT);
        lv_obj_set_style_text_opa(s->hour[i], 150, 0);
        s->hicon[i] = mk(parent, x - 2, 284, 0, &icon_24, C_TEXT, LV_TEXT_ALIGN_LEFT);
        s->htemp[i] = mk(parent, x + 24, 290, 32, &small_14, C_TEXT, LV_TEXT_ALIGN_LEFT);
    }

    s->rain_bar = lv_obj_create(parent);
    lv_obj_remove_style_all(s->rain_bar);
    lv_obj_set_pos(s->rain_bar, 0, 0);
    lv_obj_set_size(s->rain_bar, SCREEN_W, 3);
    lv_obj_set_style_bg_opa(s->rain_bar, LV_OPA_COVER, 0);
    theme_accent_bg(s->rain_bar);
    lv_obj_add_flag(s->rain_bar, LV_OBJ_FLAG_HIDDEN);

    chrome_create(parent, &s->chrome, CHROME_NONE);
    return s;
}

static void lower(char *dst, size_t n, const char *src)
{
    size_t i = 0;
    for (; src[i] && i + 1 < n; i++) {
        dst[i] = (char)tolower((unsigned char)src[i]);
    }
    dst[i] = '\0';
}

void weather_update(weather_slide_t *s, const app_state_t *st)
{
    if (!s) {
        return;
    }
    const weather_info_t *w = &st->weather;
    if (!w->valid) {
        return;
    }

    /* flat condition colour, darkened for white-text contrast */
    uint32_t a = condition_top(w->code, w->is_day), b = condition_bottom(w->code, w->is_day);
    uint32_t r = (((a >> 16) & 0xFF) + ((b >> 16) & 0xFF)) * 3 / 8;
    uint32_t g = (((a >> 8) & 0xFF) + ((b >> 8) & 0xFF)) * 3 / 8;
    uint32_t bl = ((a & 0xFF) + (b & 0xFF)) * 3 / 8;
    lv_obj_t *parent = lv_obj_get_parent(s->loc);
    lv_obj_set_style_bg_color(parent, lv_color_make(r, g, bl), 0);
    lv_obj_set_style_bg_grad_dir(parent, LV_GRAD_DIR_NONE, 0);

    int64_t age = w->updated_us > 0 ? (esp_timer_get_time() - w->updated_us) / 60000000 : -1;
    char city[32];
    size_t ci = 0;
    const char *cn = ui_city();
    for (; cn[ci] && ci + 1 < sizeof(city); ci++) {
        city[ci] = (char)toupper((unsigned char)cn[ci]);
    }
    city[ci] = '\0';
    if (age < 0) lv_label_set_text(s->loc, city);
    else if (age < 1) ui_label_fmt(s->loc, "%s \xC2\xB7 JUST NOW", city);
    else ui_label_fmt(s->loc, "%s \xC2\xB7 %lld MIN AGO", city, (long long)age);

    ui_label_fmt(s->temp, "%d", (int)(w->temp_c + (w->temp_c < 0 ? -0.5f : 0.5f)));
    lv_obj_update_layout(s->temp);
    lv_obj_align_to(s->deg, s->temp, LV_ALIGN_OUT_RIGHT_TOP, 2, 16);
    lv_label_set_text(s->icon, weather_glyph(w->code, w->is_day));

    char cond[40];
    lower(cond, sizeof(cond), weather_condition_text(w->code));
    lv_label_set_text(s->cond, cond);
    ui_label_fmt(s->hilo, "high %d\xC2\xB0 \xC2\xB7 low %d\xC2\xB0 \xC2\xB7 feels %d\xC2\xB0",
                          (int)(w->tmax_c + 0.5f), (int)(w->tmin_c + 0.5f), (int)(w->feels_c + 0.5f));

    ui_label_fmt(s->dval[0], "%.0f km/h", (double)w->wind_kmh);
    ui_label_fmt(s->dval[1], "%d%%", w->humidity);
    if (w->has_aqi) {
        lv_obj_set_style_bg_color(s->aqi_dot, theme_color(aqi_color(w->aqi)), 0);
        lv_obj_clear_flag(s->aqi_dot, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_x(s->dval[2], 176);
        ui_label_fmt(s->dval[2], "%d", w->aqi);
    } else {
        lv_obj_add_flag(s->aqi_dot, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_x(s->dval[2], 164);
        lv_label_set_text(s->dval[2], "--");
    }

    for (int i = 0; i < 4; i++) {
        ui_label_fmt(s->hour[i], "%02d:00", w->hourly[i].hour);
        lv_label_set_text(s->hicon[i], weather_glyph(w->hourly[i].code, 1));
        ui_label_fmt(s->htemp[i], "%d\xC2\xB0", (int)(w->hourly[i].temp_c + 0.5f));
    }

    if (w->precip_mm > 0.05f) lv_obj_clear_flag(s->rain_bar, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s->rain_bar, LV_OBJ_FLAG_HIDDEN);
}
