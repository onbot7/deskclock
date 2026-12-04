#include "ui_internal.h"
#include <math.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "config.h"
#include "wifi.h"
#include "version.h"


/* Fastboot-style panel (Android bootloader look): black, a menu pill top
 * right, a hint under it, a red warning triangle, a red mode title and
 * "label: value" lines with coloured values (label recolor). */
#define FB_LINES 6
#define FB_RED 0xE8453C
#define FB_GREEN 0x4CAF50
typedef struct {
    lv_obj_t *title, *pill, *hint, *line[FB_LINES];
} fb_t;

struct overlay_screen {
    lv_obj_t *a_kick;
    lv_obj_t *root;
    lv_obj_t *alert;
    lv_obj_t *prov;
    lv_obj_t *standby;

    lv_obj_t *a_mag;
    lv_obj_t *a_place;
    lv_obj_t *a_meta;
    lv_obj_t *a_mmi;
    lv_obj_t *a_seg[12];


    lv_obj_t *p_qr;
    uint32_t r_tick;
    fb_t fb_prov, fb_off;
    lv_obj_t *pair, *pair_qr;          /* Pair Mode, built on first use */
    lv_obj_t *p_ip, *p_port, *p_state, *p_tok, *p_host;
};

static lv_obj_t *panel(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, 0, 0);
    lv_obj_set_size(o, SCREEN_W, SCREEN_H);
    lv_obj_set_style_bg_color(o, theme_color(C_BG), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(o, 0, 0);
    lv_obj_set_style_pad_all(o, 0, 0);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    return o;
}

static lv_obj_t *label(lv_obj_t *parent, int x, int y, int w,
                       const lv_font_t *font, uint32_t color, lv_text_align_t align)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, "");
    lv_obj_set_pos(l, x, y);
    lv_obj_set_width(l, w);
    lv_obj_set_style_text_align(l, align, 0);
    theme_style_label(l, font, color);
    return l;
}

static void tri_draw(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target(e);
    lv_area_t a;
    lv_obj_get_coords(obj, &a);
    lv_draw_triangle_dsc_t d;
    lv_draw_triangle_dsc_init(&d);
    d.color = theme_color(FB_RED);
    d.opa = LV_OPA_COVER;
    d.p[0].x = (a.x1 + a.x2) / 2;
    d.p[0].y = a.y1;
    d.p[1].x = a.x2;
    d.p[1].y = a.y2;
    d.p[2].x = a.x1;
    d.p[2].y = a.y2;
    lv_draw_triangle(lv_event_get_layer(e), &d);
}

static void fb_build(fb_t *f, lv_obj_t *p, const char *title, const char *pill)
{
    lv_obj_set_style_bg_color(p, lv_color_black(), 0);
    /* menu pill: white text, then a pale tab with a chevron */
    f->pill = label(p, 96, 46, SCREEN_W - 96 - 34, &small_14, C_TEXT, LV_TEXT_ALIGN_RIGHT);
    lv_label_set_text(f->pill, pill);
    lv_obj_t *tab = lv_obj_create(p);
    lv_obj_remove_style_all(tab);
    lv_obj_set_pos(tab, SCREEN_W - 28, 38);
    lv_obj_set_size(tab, 22, 34);
    lv_obj_set_style_radius(tab, 5, 0);
    lv_obj_set_style_bg_color(tab, theme_color(0xD9DCEE), 0);
    lv_obj_set_style_bg_opa(tab, LV_OPA_COVER, 0);
    lv_obj_clear_flag(tab, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *chev = label(tab, 0, 7, 22, &small_14, 0x3A3A48, LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(chev, ">");
    f->hint = label(p, 96, 92, SCREEN_W - 96 - 12, &tiny_12, C_TEXT, LV_TEXT_ALIGN_RIGHT);
    lv_label_set_long_mode(f->hint, LV_LABEL_LONG_WRAP);
    lv_label_set_text(f->hint, "Tap the pad to\ntry again right away");
    /* warning triangle with a black "!" */
    lv_obj_t *tri = lv_obj_create(p);
    lv_obj_remove_style_all(tri);
    lv_obj_set_pos(tri, 12, 150);
    lv_obj_set_size(tri, 30, 26);
    lv_obj_clear_flag(tri, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(tri, tri_draw, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_t *ex = label(tri, 0, 8, 30, &small_14, 0x000000, LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(ex, "!");
    f->title = label(p, 12, 186, SCREEN_W - 24, &body_18, FB_RED, LV_TEXT_ALIGN_LEFT);
    lv_label_set_text(f->title, title);
    for (int i = 0; i < FB_LINES; i++) {
        f->line[i] = label(p, 12, 212 + i * 17, SCREEN_W - 24, &small_14, C_TEXT, LV_TEXT_ALIGN_LEFT);
        lv_label_set_long_mode(f->line[i], LV_LABEL_LONG_DOT);
        lv_obj_set_height(f->line[i], 17);
        lv_label_set_recolor(f->line[i], true);
        lv_label_set_text(f->line[i], "");
    }
}

/* "Label: value", value in colour (0 = white) */
static void fb_line(fb_t *f, int i, const char *label_text, const char *value, uint32_t color)
{
    if (i < 0 || i >= FB_LINES) {
        return;
    }
    if (color) {
        ui_label_fmt(f->line[i], "%s: #%06lX %s#", label_text, (unsigned long)color, value);
    } else {
        ui_label_fmt(f->line[i], "%s: %s", label_text, value);
    }
}

overlay_t *overlay_create(lv_obj_t *parent)
{
    overlay_t *o = calloc(1, sizeof(*o));
    if (!o) {
        return NULL;
    }
    o->root = panel(parent);

    /* ---- alert: Metro alarm screen, black type on full-bleed amber ---- */
    o->alert = panel(o->root);
    lv_obj_set_style_bg_color(o->alert, theme_color(0xF0A30A), 0);

    lv_obj_t *t = label(o->alert, 10, 4, 400, &hub_44, 0x000000, LV_TEXT_ALIGN_LEFT);
    lv_label_set_text(t, "earthquake");
    /* same grid as the seismic slide: kicker 54, magnitude 74, MMI on the
     * magnitude's baseline, 12-segment intensity bar at 128 */
    o->a_kick = label(o->alert, 12, 54, SCREEN_W - 24, &tiny_12, 0x000000, LV_TEXT_ALIGN_LEFT);
    lv_label_set_text(o->a_kick, "MAGNITUDE");
    lv_obj_set_style_text_letter_space(o->a_kick, 2, 0);
    o->a_mag = label(o->alert, 8, 74, 120, &num_48, 0x000000, LV_TEXT_ALIGN_LEFT);
    o->a_mmi = label(o->alert, 100, 96, SCREEN_W - 112, &body_18, 0x000000, LV_TEXT_ALIGN_RIGHT);
    for (int i = 0; i < 12; i++) {
        o->a_seg[i] = lv_obj_create(o->alert);
        lv_obj_remove_style_all(o->a_seg[i]);
        lv_obj_set_pos(o->a_seg[i], 12 + i * 18, 128);
        lv_obj_set_size(o->a_seg[i], 16, 4);
        lv_obj_set_style_bg_opa(o->a_seg[i], LV_OPA_COVER, 0);
    }
    o->a_place = label(o->alert, 12, 140, SCREEN_W - 24, &title_24, 0x000000, LV_TEXT_ALIGN_LEFT);
    lv_obj_set_height(o->a_place, 62);
    lv_label_set_long_mode(o->a_place, LV_LABEL_LONG_DOT);
    /* two deliberate lines: where, then when */
    o->a_meta = label(o->alert, 12, 210, SCREEN_W - 24, &small_14, 0x3A2600, LV_TEXT_ALIGN_LEFT);
    lv_obj_set_height(o->a_meta, 40);
    lv_label_set_long_mode(o->a_meta, LV_LABEL_LONG_DOT);

    /* Metro "dismiss" button: square, 2 px black border */
    lv_obj_t *btn = lv_obj_create(o->alert);
    lv_obj_remove_style_all(btn);
    lv_obj_set_pos(btn, 12, 262);
    lv_obj_set_size(btn, SCREEN_W - 24, 40);
    lv_obj_set_style_border_color(btn, lv_color_black(), 0);
    lv_obj_set_style_border_width(btn, 2, 0);
    lv_obj_clear_flag(btn, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    t = label(btn, 0, 10, SCREEN_W - 24, &body_18, 0x000000, LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(t, "tap the pad to dismiss");

    /* ---- setup hotspot and no-Wi-Fi: fastboot style ---- */
    o->prov = panel(o->root);
    fb_build(&o->fb_prov, o->prov, "Setup Mode", "Retry now");
#if LV_USE_QRCODE
    o->p_qr = lv_qrcode_create(o->prov);       /* phone cameras join the hotspot */
    lv_qrcode_set_size(o->p_qr, 100);
    lv_qrcode_set_dark_color(o->p_qr, lv_color_black());
    lv_qrcode_set_light_color(o->p_qr, lv_color_white());
    lv_obj_set_pos(o->p_qr, 12, 40);
#endif
    o->standby = panel(o->root);
    fb_build(&o->fb_off, o->standby, "No Wi-Fi", "Retry now");

    return o;
}

static void show_only(overlay_t *o, lv_obj_t *which)
{
    lv_obj_t *all[4] = { o->alert, o->prov, o->standby, o->pair };
    for (int i = 0; i < 4; i++) {
        if (!all[i]) {
            continue;
        }
        if (all[i] == which) {
            lv_obj_clear_flag(all[i], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(all[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
    lv_obj_clear_flag(o->root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(o->root);
}

void overlay_hide(overlay_t *o)
{
    if (o) {
        lv_obj_add_flag(o->root, LV_OBJ_FLAG_HIDDEN);
    }
}

static const char *roman_str(int v)
{
    static const char *const r[12] = {
        "I", "II", "III", "IV", "V", "VI", "VII", "VIII", "IX", "X", "XI", "XII"
    };
    if (v < 1) v = 1;
    if (v > 12) v = 12;
    return r[v - 1];
}

void overlay_show_alert(overlay_t *o, const app_state_t *st)
{
    if (!o) {
        return;
    }
    const quake_info_t *q = &st->quake;
    ui_label_fmt(o->a_mag, "%.1f", (double)q->mag);
    if (q->mmi > 0) {
        ui_label_fmt(o->a_mmi, "MMI %s", roman_str(q->mmi));
    } else if (q->est_mmi > 1) {
        ui_label_fmt(o->a_mmi, "MMI %s here", roman_str(q->est_mmi));
    } else {
        lv_label_set_text(o->a_mmi, "not felt here");
    }
    lv_label_set_text(o->a_place, q->place[0] ? q->place : "Unknown location");
    int shown = q->mmi > 0 ? q->mmi : q->est_mmi;
    for (int i = 0; i < 12; i++) {
        lv_obj_set_style_bg_color(o->a_seg[i], theme_color(i < shown ? 0x000000 : 0xC07F00), 0);
    }
    /* compass direction from home: "42 km NE" */
    static const char *const dir8[8] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };
    char age[32], meta[96];
    quake_age_text(age, sizeof(age), q->age_s);
    if (ui_quake_km(q) > 500) {
        /* privacy: no distance/bearing for far quakes (see screen_quake.c) */
        snprintf(meta, sizeof(meta), "%.0f km deep\n%s", (double)q->depth_km, age);
    } else {
        snprintf(meta, sizeof(meta), "%d km %s \xC2\xB7 %.0f km deep\n%s",
                 ui_quake_km(q), dir8[(int)((ui_quake_bearing(q) + 22.5) / 45.0) % 8],
                 (double)q->depth_km, age);
    }
    lv_label_set_text(o->a_kick, ui_quake_km(q) <= 500 ? "NEARBY EARTHQUAKE" : "MAGNITUDE");
    lv_label_set_text(o->a_meta, meta);
    show_only(o, o->alert);
}

void overlay_show_provision(overlay_t *o, const app_state_t *st)
{
    (void)st;
    if (!o) {
        return;
    }
    char payload[96];
    snprintf(payload, sizeof(payload), "WIFI:T:WPA;S:%s;P:%s;;", wifi_setup_ssid(), wifi_setup_pass());
#if LV_USE_QRCODE
    static char last[112];
    if (o->p_qr && strcmp(last, payload) != 0) {
        snprintf(last, sizeof(last), "%s", payload);
        lv_qrcode_update(o->p_qr, payload, strlen(payload));
    }
#endif
    fb_t *f = &o->fb_prov;
    char pw[12];
    snprintf(pw, sizeof(pw), "%.4s %.4s", wifi_setup_pass(), wifi_setup_pass() + 4);
    fb_line(f, 0, "Hotspot", wifi_setup_ssid(), 0);
    fb_line(f, 1, "Password", pw, 0);
    fb_line(f, 2, "Then open", "192.168.4.1:8266", 0);
    fb_line(f, 3, "Saved network", g_cfg.wifi_ssid[0] ? g_cfg.wifi_ssid : "none", 0);
    /* nearby networks, one every 3 s */
    static wifi_scan_ap_t ap[WIFI_SCAN_MAX];
    int n = wifi_scan_results(ap, WIFI_SCAN_MAX);
    if (n == 0) {
        fb_line(f, 4, "Nearby", "scanning...", 0);
    } else {
        int i = (int)((o->r_tick++ / 3) % (uint32_t)n);
        char v[48];
        snprintf(v, sizeof(v), "%.24s %d dBm", ap[i].ssid, ap[i].rssi);
        fb_line(f, 4, "Nearby", v, 0);
    }
    fb_line(f, 5, "Wi-Fi state", "not connected", FB_RED);
    show_only(o, o->prov);
}

void overlay_show_standby(overlay_t *o, const app_state_t *st)
{
    (void)st;
    if (!o) {
        return;
    }
    fb_t *f = &o->fb_off;
    int fails = wifi_fail_count(), out = wifi_outage_s();
    char v[32];
    fb_line(f, 0, "Network", g_cfg.wifi_ssid[0] ? g_cfg.wifi_ssid : "none", 0);
    fb_line(f, 1, "Status", fails ? "reconnecting" : "joining", fails ? FB_RED : FB_GREEN);
    snprintf(v, sizeof(v), "%d", fails);
    fb_line(f, 2, "Attempts", v, 0);
    if (out >= 60) {
        snprintf(v, sizeof(v), "%d min", out / 60);
    } else {
        snprintf(v, sizeof(v), "%d s", out);
    }
    fb_line(f, 3, "Offline for", v, 0);
    fb_line(f, 4, "Clock IP", "none", 0);
    fb_line(f, 5, "Firmware", FW_VERSION, 0);
    show_only(o, o->standby);
}

/* ---- Pair Mode ----------------------------------------------------------
 * The pairing code on the clock's own screen: QR for the app's scanner
 * ({"ip","t"}, the app's QrPayload) and the same values in text for typing
 * them in. Only someone at the clock sees the token. */
bool overlay_pair_shown(overlay_t *o)
{
    return o && o->pair && !lv_obj_has_flag(o->root, LV_OBJ_FLAG_HIDDEN) &&
           !lv_obj_has_flag(o->pair, LV_OBJ_FLAG_HIDDEN);
}

void overlay_show_pair(overlay_t *o, const app_state_t *st)
{
    (void)st;
    if (!o) {
        return;
    }
    /* Metro, like the slides: hub header, accent kicker, the QR on a white
     * card with the address beside it, the token big in groups of 8 */
    if (!o->pair) {
        o->pair = panel(o->root);
        lv_obj_set_style_bg_color(o->pair, lv_color_black(), 0);
        lv_obj_t *t = label(o->pair, 10, 4, 400, &hub_44, C_TEXT, LV_TEXT_ALIGN_LEFT);
        lv_label_set_text(t, "pair");
        theme_kicker(o->pair, 12, 54, "SCAN IT IN THE APP");
        lv_obj_t *card = lv_obj_create(o->pair);
        lv_obj_remove_style_all(card);
        lv_obj_set_pos(card, 12, 74);
        lv_obj_set_size(card, 116, 116);
        lv_obj_set_style_bg_color(card, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
        lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
#if LV_USE_QRCODE
        o->pair_qr = lv_qrcode_create(card);
        lv_qrcode_set_size(o->pair_qr, 104);
        lv_qrcode_set_dark_color(o->pair_qr, lv_color_black());
        lv_qrcode_set_light_color(o->pair_qr, lv_color_white());
        lv_obj_set_pos(o->pair_qr, 6, 6);
#endif
        lv_obj_t *k = label(o->pair, 140, 76, 88, &tiny_12, C_MUTED, LV_TEXT_ALIGN_LEFT);
        lv_label_set_text(k, "IP");
        lv_obj_set_style_text_letter_space(k, 2, 0);
        o->p_ip = label(o->pair, 140, 91, 92, &small_14, C_TEXT, LV_TEXT_ALIGN_LEFT);
        o->p_port = label(o->pair, 140, 109, 92, &tiny_12, C_MUTED, LV_TEXT_ALIGN_LEFT);
        /* the clock's name on the network, an alternative to the IP */
        o->p_host = label(o->pair, 140, 123, 96, &tiny_12, C_MUTED, LV_TEXT_ALIGN_LEFT);
        lv_label_set_long_mode(o->p_host, LV_LABEL_LONG_DOT);
        k = label(o->pair, 140, 146, 88, &tiny_12, C_MUTED, LV_TEXT_ALIGN_LEFT);
        lv_label_set_text(k, "STATUS");
        lv_obj_set_style_text_letter_space(k, 2, 0);
        o->p_state = label(o->pair, 140, 161, 92, &small_14, C_TEXT, LV_TEXT_ALIGN_LEFT);
        lv_label_set_long_mode(o->p_state, LV_LABEL_LONG_WRAP);
        k = label(o->pair, 12, 204, 120, &tiny_12, C_MUTED, LV_TEXT_ALIGN_LEFT);
        lv_label_set_text(k, "TOKEN");
        lv_obj_set_style_text_letter_space(k, 2, 0);
        o->p_tok = label(o->pair, 12, 219, SCREEN_W - 24, &body_18, C_TEXT, LV_TEXT_ALIGN_LEFT);
        lv_obj_set_style_text_letter_space(o->p_tok, 1, 0);
        k = label(o->pair, 12, 298, SCREEN_W - 24, &tiny_12, C_MUTED, LV_TEXT_ALIGN_LEFT);
        lv_label_set_text(k, "tap the pad to close");
    }
    char payload[112];
    snprintf(payload, sizeof(payload), "{\"ip\":\"%s\",\"p\":%d,\"t\":\"%s\"}", wifi_ip(),
             CONFIG_DESKCLOCK_API_PORT, g_cfg.api_token);
#if LV_USE_QRCODE
    static char last[112];
    if (o->pair_qr && strcmp(last, payload) != 0) {
        snprintf(last, sizeof(last), "%s", payload);
        lv_qrcode_update(o->pair_qr, payload, strlen(payload));
    }
#endif
    lv_label_set_text(o->p_ip, wifi_ip());
    ui_label_fmt(o->p_port, "port %d", CONFIG_DESKCLOCK_API_PORT);
    lv_label_set_text(o->p_state, g_cfg.paired ? "paired" : "waiting");
    lv_obj_set_style_text_color(o->p_state, theme_color(g_cfg.paired ? FB_GREEN : C_TEXT), 0);
    /* a made-on-the-clock token (32 hex) in groups of 8, two a line; the app
     * ignores the spaces. Any other token (set at build time) as it is. */
    char tok[64];
    size_t n = 0;
    const char *src = g_cfg.api_token;
    bool group = strlen(src) == 32;
    for (size_t i = 0; src[i] && n + 3 < sizeof(tok); i++) {
        if (group && i && i % 8 == 0) {
            tok[n++] = (i % 16 == 0) ? '\n' : ' ';
        }
        tok[n++] = src[i];
    }
    tok[n] = '\0';
    lv_label_set_text(o->p_tok, tok);
    ui_label_fmt(o->p_host, "%s.local", g_cfg.hostname);
    show_only(o, o->pair);
}
