#include "ui_internal.h"

#include <math.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "config.h"
#include "map_mask.h"
#include "wifi.h"

static const char *const ROMAN[12] = {
    "I", "II", "III", "IV", "V", "VI", "VII", "VIII", "IX", "X", "XI", "XII"
};

struct quake_slide {
    chrome_t chrome;
    lv_obj_t *mag;
    lv_obj_t *mmi;
    lv_obj_t *seg[12];
    lv_obj_t *place;
    lv_obj_t *meta;
    lv_obj_t *map;
    lv_obj_t *canvas;
    lv_obj_t *dot;
    lv_obj_t *coords;
    lv_obj_t *time;
    lv_obj_t *kick;
    lv_obj_t *radar;
    lv_obj_t *rdot;
    lv_obj_t *rlabel;
};

quake_slide_t *quake_create(lv_obj_t *parent)
{
    quake_slide_t *s = calloc(1, sizeof(*s));
    if (!s) {
        return NULL;
    }
    /* Header "seismic" is drawn by ui.c. Big light magnitude, MMI to the right. */
    s->kick = theme_kicker(parent, 12, 54, "MAGNITUDE");
    s->mag = lv_label_create(parent);
    lv_label_set_text(s->mag, "--");
    lv_obj_set_pos(s->mag, 8, 74);
    theme_style_label(s->mag, &num_48, C_TEXT);

    s->mmi = lv_label_create(parent);
    lv_label_set_text(s->mmi, "");
    lv_obj_set_pos(s->mmi, 110, 104);
    lv_obj_set_width(s->mmi, 118);
    lv_obj_set_style_text_align(s->mmi, LV_TEXT_ALIGN_RIGHT, 0);
    theme_style_label(s->mmi, &small_14, C_AMBER);

    for (int i = 0; i < 12; i++) {
        s->seg[i] = lv_obj_create(parent);
        lv_obj_remove_style_all(s->seg[i]);
        lv_obj_set_pos(s->seg[i], 12 + i * 18, 128);
        lv_obj_set_size(s->seg[i], 16, 4);
        lv_obj_set_style_radius(s->seg[i], 0, 0);
        lv_obj_set_style_bg_color(s->seg[i], theme_color(C_LINE), 0);
        lv_obj_set_style_bg_opa(s->seg[i], LV_OPA_COVER, 0);

    }

    s->place = lv_label_create(parent);
    lv_label_set_text(s->place, "");
    /* two wrapped lines, never a marquee (it was always caught mid-word) */
    lv_obj_set_pos(s->place, 12, 136);
    lv_obj_set_width(s->place, SCREEN_W - 24);
    lv_obj_set_height(s->place, 46);
    lv_label_set_long_mode(s->place, LV_LABEL_LONG_DOT);
    theme_style_label(s->place, &body_18, C_TEXT);

    s->meta = lv_label_create(parent);
    lv_label_set_text(s->meta, "");
    lv_obj_set_pos(s->meta, 12, 182);
    lv_obj_set_width(s->meta, SCREEN_W - 24);
    lv_label_set_long_mode(s->meta, LV_LABEL_LONG_SCROLL_CIRCULAR);
    theme_style_label(s->meta, &tiny_12, C_MUTED);

    /* Real world map: Natural Earth 1:110m land rasterised to 1 bit per
     * pixel (tools/gen_map.py) and painted through a two-colour I1 canvas.
     * The card is 2 px larger than the mask so the 1 px border does not
     * clip the last row/column. */
    s->map = lv_obj_create(parent);
    lv_obj_remove_style_all(s->map);
    lv_obj_set_pos(s->map, 7, 200);
    lv_obj_set_size(s->map, map_mask_w + 2, map_mask_h + 2);
    lv_obj_set_style_bg_color(s->map, theme_color(C_CARD), 0);
    lv_obj_set_style_bg_opa(s->map, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s->map, 0, 0);
    lv_obj_set_style_border_width(s->map, 1, 0);
    lv_obj_set_style_border_color(s->map, theme_color(C_LINE), 0);
    lv_obj_set_style_pad_all(s->map, 0, 0);
    lv_obj_clear_flag(s->map, LV_OBJ_FLAG_SCROLLABLE);

    /* LVGL stores the 2-entry I1 palette IN LINE at the start of the buffer
     * (lv_draw_buf_set_palette writes data[0..7]); the pixel bytes start at
     * data+8. The old buffer had no palette space, so setting the palette
     * overwrote the first 8 mask bytes and the renderer read every row 8
     * bytes late - that was the "artifact" / stripe pattern. */
    static uint8_t map_buf[28 * 112 + 8];
    memcpy(map_buf + 8, map_mask_bits, map_mask_stride * map_mask_h);

    s->canvas = lv_canvas_create(s->map);
    lv_canvas_set_buffer(s->canvas, map_buf, map_mask_w, map_mask_h,
                         LV_COLOR_FORMAT_I1);
    lv_canvas_set_palette(s->canvas, 0, lv_color_to_32(theme_color(C_CARD), LV_OPA_COVER));
    lv_canvas_set_palette(s->canvas, 1, lv_color_to_32(theme_color(0x39435A), LV_OPA_COVER));
    lv_obj_set_pos(s->canvas, 0, 0);

    s->dot = lv_obj_create(s->map);
    lv_obj_remove_style_all(s->dot);
    lv_obj_set_size(s->dot, 6, 6);
    lv_obj_set_style_radius(s->dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s->dot, theme_color(0xFF3B30), 0);
    lv_obj_set_style_bg_opa(s->dot, LV_OPA_COVER, 0);
    lv_obj_add_flag(s->dot, LV_OBJ_FLAG_HIDDEN);

    /* The coordinates are printed on the map so its placement is verifiable
     * without reading a 224 px world map. */
    s->coords = lv_label_create(s->map);
    lv_label_set_text(s->coords, "");
    lv_obj_set_pos(s->coords, 4, map_mask_h - 15);
    lv_obj_set_width(s->coords, map_mask_w - 8);
    lv_obj_set_style_text_align(s->coords, LV_TEXT_ALIGN_LEFT, 0);
    theme_style_label(s->coords, &tiny_12, C_MUTED);

    /* event time printed on the map, top-right */
    s->time = lv_label_create(s->map);
    lv_label_set_text(s->time, "");
    lv_obj_set_pos(s->time, 4, 3);
    lv_obj_set_width(s->time, map_mask_w - 8);
    lv_obj_set_style_text_align(s->time, LV_TEXT_ALIGN_RIGHT, 0);
    theme_style_label(s->time, &tiny_12, C_MUTED);
    /* Text over the land mask was illegible on the panel; the age is in the
     * meta line. Kept as objects (hidden) so quake_update stays unchanged. */
    lv_obj_add_flag(s->time, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s->coords, LV_OBJ_FLAG_HIDDEN);

    /* Nearby radar (<= 500 km): home at the centre, rings at 1/3, 2/3 and
     * 500 km, epicentre at its true bearing. Plain lv_obj circles: cheap. */
    s->radar = lv_obj_create(parent);
    lv_obj_remove_style_all(s->radar);
    lv_obj_set_pos(s->radar, 0, 198);
    lv_obj_set_size(s->radar, SCREEN_W, 120);
    lv_obj_clear_flag(s->radar, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    for (int k = 1; k <= 3; k++) {
        int r = 19 * k;
        lv_obj_t *c = lv_obj_create(s->radar);
        lv_obj_remove_style_all(c);
        lv_obj_set_size(c, r * 2, r * 2);
        lv_obj_set_pos(c, 120 - r, 60 - r);
        lv_obj_set_style_radius(c, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_border_width(c, 1, 0);
        lv_obj_set_style_border_color(c, theme_color(k == 3 ? C_MUTED : C_LINE), 0);
        lv_obj_set_style_border_opa(c, LV_OPA_COVER, 0);
    }
    lv_obj_t *home = lv_obj_create(s->radar);
    lv_obj_remove_style_all(home);
    lv_obj_set_size(home, 6, 6);
    lv_obj_set_pos(home, 117, 57);
    lv_obj_set_style_bg_color(home, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(home, LV_OPA_COVER, 0);
    s->rdot = lv_obj_create(s->radar);
    lv_obj_remove_style_all(s->rdot);
    lv_obj_set_size(s->rdot, 10, 10);
    lv_obj_set_style_radius(s->rdot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s->rdot, theme_color(0xFF3B30), 0);
    lv_obj_set_style_bg_opa(s->rdot, LV_OPA_COVER, 0);
    s->rlabel = lv_label_create(s->radar);
    lv_obj_set_pos(s->rlabel, 182, 104);
    theme_style_label(s->rlabel, &tiny_12, C_MUTED);
    lv_label_set_text(s->rlabel, "500 km");
    lv_obj_t *n = lv_label_create(s->radar);
    lv_obj_set_pos(n, 116, 0);
    theme_style_label(n, &tiny_12, C_MUTED);
    lv_label_set_text(n, "N");
    lv_obj_add_flag(s->radar, LV_OBJ_FLAG_HIDDEN);

    chrome_create(parent, &s->chrome, CHROME_NONE);
    return s;
}

static const char *roman(int v)
{
    if (v < 1) v = 1;
    if (v > 12) v = 12;
    return ROMAN[v - 1];
}

void quake_age_text(char *buf, size_t len, int64_t age_s)
{
    if (age_s < 90) {
        snprintf(buf, len, "just now");
    } else if (age_s < 5400) {
        snprintf(buf, len, "%lld min ago", (long long)(age_s / 60));
    } else if (age_s < 172800) {
        snprintf(buf, len, "%lld h ago", (long long)(age_s / 3600));
    } else {
        snprintf(buf, len, "%lld d ago", (long long)(age_s / 86400));
    }
}

/* Equirectangular projection used by tools/gen_map.py. */
static void project(double lat, double lon, int *x, int *y)
{
    double fx = (lon + 180.0) / 360.0 * (double)map_mask_w;
    double fy = (90.0 - lat) / 180.0 * (double)map_mask_h;
    int ix = (int)lround(fx);
    int iy = (int)lround(fy);
    if (ix < 0) ix = 0;
    if (ix > map_mask_w - 1) ix = map_mask_w - 1;
    if (iy < 0) iy = 0;
    if (iy > map_mask_h - 1) iy = map_mask_h - 1;
    *x = ix;
    *y = iy;
}

void quake_update(quake_slide_t *s, const app_state_t *st)
{
    if (!s) {
        return;
    }
    const quake_info_t *q = &st->quake;
    if (!q->valid) {
        return;
    }

    ui_label_fmt(s->mag, "%.1f", (double)q->mag);
    int shown = q->mmi > 0 ? q->mmi : q->est_mmi;
    /* the event's own intensity (USGS) if known, else what reaches here;
     * far quakes said "est. MMI I", which read as broken */
    if (q->mmi > 0) {
        ui_label_fmt(s->mmi, "MMI %s", roman(q->mmi));
    } else if (q->est_mmi > 1) {
        ui_label_fmt(s->mmi, "MMI %s here", roman(q->est_mmi));
    } else {
        lv_label_set_text(s->mmi, "not felt here");
    }

    for (int i = 0; i < 12; i++) {
        uint32_t col = C_LINE;
        if (i < shown) {
            if (shown <= 4) {
                col = C_GOOD;
            } else if (shown <= 6) {
                col = C_AMBER;
            } else {
                col = C_BAD;
            }
        }
        lv_obj_set_style_bg_color(s->seg[i], theme_color(col), 0);
    }

    /* Fit the whole place name in its 46 px box: two lines at 18 px, else
     * the smaller fonts (three lines), and only then "..." */
    {
        const char *txt = q->place[0] ? q->place : "Unknown location";
        static const lv_font_t *const fonts[] = { &body_18, &small_14, &tiny_12 };
        const lv_font_t *use = fonts[2];
        for (size_t i = 0; i < sizeof(fonts) / sizeof(fonts[0]); i++) {
            lv_point_t sz;
            lv_text_get_size(&sz, txt, fonts[i], 0, 0, SCREEN_W - 24, LV_TEXT_FLAG_NONE);
            if (sz.y <= 46) {
                use = fonts[i];
                break;
            }
        }
        lv_obj_set_style_text_font(s->place, use, 0);
        lv_label_set_text(s->place, txt);
    }

    char age[32];
    quake_age_text(age, sizeof(age), q->age_s);
    /* Privacy: a far quake's distance plus its named epicentre would let
     * anyone looking at the clock triangulate where it lives, so the
     * distance only shows within 500 km (the API still reports it). */
    bool far = ui_quake_km(q) > 500;
    if (far) {
        ui_label_fmt(s->meta, "%.0f km deep \xC2\xB7 %s", (double)q->depth_km, age);
    } else {
        ui_label_fmt(s->meta, "%d km \xC2\xB7 %.0f km deep \xC2\xB7 %s",
                              ui_quake_km(q), (double)q->depth_km, age);
    }

    /* nearby: radar instead of the world map */
    bool nearby = ui_quake_km(q) > 0 && ui_quake_km(q) <= 500;
    {
        char src[8];
        snprintf(src, sizeof(src), "%s", q->src[0] ? q->src : "usgs");
        for (char *c = src; *c; c++) *c = (char)toupper((unsigned char)*c);
        if (far) {
            ui_label_fmt(s->kick, "GLOBAL \xC2\xB7 %s", src);
        } else {
            ui_label_fmt(s->kick, "%s \xC2\xB7 %d KM \xC2\xB7 %s", nearby ? "NEARBY" : "GLOBAL",
                                  ui_quake_km(q), src);
        }
    }
    if (nearby) {
        double brg = ui_quake_bearing(q) * M_PI / 180.0;
        double r = ui_quake_km(q) / 500.0 * 57.0;
        int dx = (int)lround(sin(brg) * r), dy = (int)lround(-cos(brg) * r);
        lv_obj_set_pos(s->rdot, 120 + dx - 5, 60 + dy - 5);
        lv_obj_clear_flag(s->radar, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s->map, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s->radar, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(s->map, LV_OBJ_FLAG_HIDDEN);
    }

    /* Single epicentre marker. Equirectangular projection is identical to
     * tools/gen_map.py, so lat/lon from the API land on the right coastline. */
    int qx, qy;
    project(q->lat, q->lon, &qx, &qy);
    ui_label_fmt(s->coords, "%.2f%s %.2f%s",
                          fabs((double)q->lat), q->lat < 0 ? "S" : "N",
                          fabs((double)q->lon), q->lon < 0 ? "W" : "E");

    /* Fixed 6 px red dot: magnitude is already in the headline, and a big
     * amber blob on a 224 px map is impossible to locate accurately. */
    const int size = 6;
    if (qx < size / 2) qx = size / 2;
    if (qx > map_mask_w - size / 2) qx = map_mask_w - size / 2;
    if (qy < size / 2) qy = size / 2;
    if (qy > map_mask_h - size / 2) qy = map_mask_h - size / 2;
    lv_obj_set_pos(s->dot, qx - size / 2, qy - size / 2);
    lv_obj_clear_flag(s->dot, LV_OBJ_FLAG_HIDDEN);

    if (q->time_epoch > 0) {
        time_t t = (time_t)q->time_epoch;
        struct tm tm;
        localtime_r(&t, &tm);
        char buf[32];
        strftime(buf, sizeof(buf), "%d %b %H:%M", &tm);
        lv_label_set_text(s->time, buf);
    } else {
        lv_label_set_text(s->time, "");
    }

    chrome_update(&s->chrome, q->src[0] ? q->src : "usgs", q->updated_us,
                  wifi_rssi(), st->net == NET_ONLINE);
}
