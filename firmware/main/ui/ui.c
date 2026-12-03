#include "ui.h"
#include "ui_internal.h"

#include <math.h>
#include <string.h>
#include "esp_lvgl_port.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "app_state.h"
#include "art.h"
#include "config.h"
#include "led.h"
#include "wifi.h"
#include "backlight.h"
#include "time_sync.h"
#include "feeds_store.h"
#include "hangwd.h"
#include "wallpaper.h"

static lv_obj_t *s_root;
static lv_obj_t *s_slide_obj[SLIDE_COUNT + 1];
/* Slides are built when shown and deleted when hidden (Task 4, memory):
 * only the clock stays resident (its wallpaper tone analysis is costly).
 * Screen structs are plain calloc'd blocks whose LVGL children die with the
 * slide object; static buffers (sparkline, quake map) live in their files. */
typedef struct {
    void *(*create)(lv_obj_t *parent);
    void (*update)(void *s, const app_state_t *st);
    bool resident;
} slide_ops_t;

#define OPS(name, res) { (void *(*)(lv_obj_t *))name##_create, \
                         (void (*)(void *, const app_state_t *))name##_update, res }
static const slide_ops_t k_ops[SLIDE_COUNT + 1] = {
    [1] = OPS(clock, true),
    [2] = OPS(weather, false),
    [3] = OPS(media, false),
    [4] = OPS(quake, false),
    [5] = OPS(system, false),
    [6] = OPS(focus, false),
    [7] = OPS(notify, false),
    [9] = { (void *(*)(lv_obj_t *))card1_create, (void (*)(void *, const app_state_t *))card_update, false },
    [10] = { (void *(*)(lv_obj_t *))card2_create, (void (*)(void *, const app_state_t *))card_update, false },
    [11] = { (void *(*)(lv_obj_t *))card3_create, (void (*)(void *, const app_state_t *))card_update, false },
    [12] = { (void *(*)(lv_obj_t *))card4_create, (void (*)(void *, const app_state_t *))card_update, false },
};
static void *s_slide[SLIDE_COUNT + 1];
static lv_obj_t *s_backdrop[SLIDE_COUNT + 1];
static uint32_t s_wall_gen;
static volatile bool s_tap, s_hold;

void ui_touch_tap(void) { s_tap = true; }
void ui_touch_hold(void) { s_hold = true; }

/* Pair Mode: the pairing code (host, IP, token) shown on the clock's own
 * screen. Being at the clock is the proof of ownership; the token is never
 * served over the network without it. Shown after setup until a phone pairs
 * (first 10 minutes), and for 2 minutes on a 3 s hold. Tap closes it. */
static volatile bool s_pair_req, s_pair_off;
static int64_t s_pair_until;
static bool s_pair_auto_done;

void ui_touch_long_hold(void) { s_pair_req = true; }
void ui_show_pairing(bool on) { if (on) s_pair_req = true; else s_pair_off = true; }

/* Zune hub headers (lowercase, oversized, clipped). NULL = slide has none
 * (the clock is a lock screen; music is all album art). */
static const char *const k_hub[SLIDE_COUNT + 1] = {
    [1] = "clock", [2] = "weather", [3] = "music", [4] = "seismic",
    [5] = "system", [6] = "focus", [7] = "notifications"
};
static const bool k_has_hub[SLIDE_COUNT + 1] = {
    [2] = true, [3] = true, [4] = true, [5] = true, [6] = true, [7] = true,
    [9] = true, [10] = true, [11] = true, [12] = true,
};

/* Hub title: fixed for built-in slides, the card's own title for 9-12. */
static const char *hub_name(int id, char *buf, size_t len)
{
    if (id >= 9 && id <= 12) {
        card_title(id - 9, buf, len);
        return buf;
    }
    return id >= 1 && id <= SLIDE_COUNT && k_hub[id] ? k_hub[id] : "";
}

static int dwell_for(int id)
{
    return id >= 9 && id <= 12 ? card_dwell(id - 9) : config_dwell_for(id);
}

static int s_led_owner;     /* slide whose ui_slide_led effect is running, 0 = none */
static char s_led_mode[16];
static int64_t s_alert_until_us;   /* price-alert ring blink, 10 s */
static int s_current;

/* Lyrics view: the music slide is staying up - pinned by the app or the pad,
 * or "keep music on screen" while something plays. */
static volatile bool s_lyrics_view;
bool ui_lyrics_view(void)
{
    return s_lyrics_view;
}

void ui_slide_led(const char *mode)
{
    led_override(mode);
    s_led_owner = mode && mode[0] ? s_current : 0;
    snprintf(s_led_mode, sizeof(s_led_mode), "%s", mode ? mode : "");
}
static lv_obj_t *s_hub[SLIDE_COUNT + 1];
static overlay_t *s_overlay;

static int64_t s_started_us;
static bool s_offline_shown;    /* offline panel already up this outage */
static uint32_t s_last_art_gen;
static int s_order[SLIDE_COUNT];
static int s_order_n;
static bool s_alert_shown;
static volatile bool s_boot_req;
uint32_t s_vis_fixes;   /* exported to /status: times the invariant had to act */

void ui_request_boot_preview(void)
{
    s_boot_req = true;
}

static bool slide_has_data(int id, const app_state_t *st)
{
    switch (id) {
    case 1:
        return true;
    case 2:
        return st->weather.valid;
    case 3:
        /* Now Playing is always in the rotation. When nothing is playing we
         * keep the last track's art on screen until a new song replaces it. */
        return true;
    case 4:
        return st->quake.valid && st->quake.mag >= 4.0f && st->quake.age_s <= 86400;
    case 5:
        return true;
    case 6:
        {
            pomo_t p;
            feeds_pomo_get(&p);
            return pomo_active(&p);
        }
    case 7:
        /* Only while a notification is recent enough to still be interesting. */
        {
            const notify_info_t *n = app_state_notify_at(st, 0);
            if (!n) {
                return false;
            }
            int64_t age = esp_timer_get_time() - n->ts;
            return n->ts > 0 && age <= 3600LL * 1000000;
        }
    case 9: case 10: case 11: case 12: {
        if (!time_is_synced()) {
            return false;
        }
        struct tm tm;
        time_get_local(&tm);
        return card_has_data(id - 9, (tm.tm_wday + 6) % 7, tm.tm_hour);
    }
    default:
        return false;
    }
}

static void build_order(const app_state_t *st)
{
    s_order_n = 0;
    for (int i = 0; i < SLIDE_COUNT; i++) {
        int id = g_cfg.slide_order[i];
        if (id < 1 || id > SLIDE_COUNT || !k_ops[id].create || !g_cfg.slide_enabled[id - 1]) {
            continue;
        }
        bool dup = false;
        for (int k = 0; k < s_order_n; k++) {
            if (s_order[k] == id) {
                dup = true;
                break;
            }
        }
        if (dup || !slide_has_data(id, st)) {
            continue;
        }
        s_order[s_order_n++] = id;
    }
    if (s_order_n == 0) {
        s_order[s_order_n++] = 1;
    }
}

static void update_slide(int id, const app_state_t *st)
{
    if (id >= 1 && id <= SLIDE_COUNT && k_ops[id].update && s_slide[id]) {
        k_ops[id].update(s_slide[id], st);
    }
}

static lv_obj_t *slide_container(void)
{
    lv_obj_t *o = lv_obj_create(s_root);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, 0, 0);
    lv_obj_set_size(o, SCREEN_W, SCREEN_H);
    lv_obj_set_style_bg_color(o, theme_color(C_BG), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(o, 0, 0);
    lv_obj_set_style_pad_all(o, 0, 0);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    /* below the overlay, boot screen and showcase panel */
    lv_obj_move_to_index(o, 0);
    return o;
}

static bool slide_build(int id)
{
    if (s_slide_obj[id]) {
        return true;
    }
    if (!k_ops[id].create) {
        return false;
    }
    lv_obj_t *o = slide_container();
    void *s = k_ops[id].create(o);
    if (!s) {
        lv_obj_delete(o);
        return false;
    }
    s_slide_obj[id] = o;
    s_slide[id] = s;
    /* every slide sits on the dimmed wallpaper, except the clock (shows the
     * wallpaper itself) */
    if (id != 1) {
        s_backdrop[id] = backdrop_attach(o);
    }
    if (k_has_hub[id]) {
        char t[24];
        s_hub[id] = theme_hub_header(o, hub_name(id, t, sizeof(t)), "");
    }
    return true;
}

static void slide_drop(int id)
{
    if (!s_slide_obj[id] || k_ops[id].resident) {
        return;
    }
    lv_obj_delete(s_slide_obj[id]);     /* children, label scroll anims, hub glide */
    free(s_slide[id]);
    s_slide_obj[id] = NULL;
    s_slide[id] = NULL;
    s_hub[id] = NULL;
    s_backdrop[id] = NULL;
}

static void x_cb(void *var, int32_t v)
{
    lv_obj_set_x((lv_obj_t *)var, v);
}

static void ty_cb(void *var, int32_t v)
{
    lv_obj_set_style_translate_y((lv_obj_t *)var, v, 0);
}

/* Slide entrance: the hero block under the hub header (kicker, big number,
 * first lines) glides up 12 px, row by row, while the header slides in.
 * Transform only (no opacity: translucent layers are what stuttered) and only
 * the top of the slide, so each frame stays a small SPI transfer. */
static void content_glide(int id)
{
    lv_obj_t *obj = s_slide_obj[id];
    uint32_t n = lv_obj_get_child_count(obj);
    for (uint32_t i = 0; i < n; i++) {
        lv_obj_t *c = lv_obj_get_child(obj, (int32_t)i);
        if (c == s_backdrop[id] || c == s_hub[id] || lv_obj_has_flag(c, LV_OBJ_FLAG_HIDDEN)) {
            continue;
        }
        int32_t y = lv_obj_get_y(c);
        if (y < 48 || y >= 150) {
            continue;
        }
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, c);
        lv_anim_set_exec_cb(&a, ty_cb);
        lv_anim_set_values(&a, 12, 0);
        lv_anim_set_duration(&a, 240);
        lv_anim_set_delay(&a, 40 + (uint32_t)((y - 48) / 24) * 30);
        lv_anim_set_early_apply(&a, true);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
        lv_anim_start(&a);
    }
}

static void anim(void *var, lv_anim_exec_xcb_t cb, int32_t from, int32_t to, uint32_t ms,
                 lv_anim_path_cb_t path, lv_anim_completed_cb_t done)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, var);
    lv_anim_set_exec_cb(&a, cb);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_duration(&a, ms);
    lv_anim_set_path_cb(&a, path);
    if (done) lv_anim_set_completed_cb(&a, done);
    lv_anim_start(&a);
}

static int next_slide(int current);

/* Zune pivot, sized for a 40 MHz SPI panel: the content cuts over in one
 * frame and only the hub header glides in from the right. Moving or fading
 * the whole 240x320 screen meant a full repaint plus a translucent layer
 * every frame (>= 31 ms of SPI alone) and looked choppy on hardware; the
 * header strip is ~1/6 of the screen and animates smoothly. */
static void show_slide(int id, const app_state_t *st)
{
    if (id < 1 || id > SLIDE_COUNT || !k_ops[id].create) {
        return;
    }

    if (s_led_owner && s_led_owner != id) {
        led_override(NULL);         /* the slide that owned the ring is leaving */
        s_led_owner = 0;
    }
    /* Drop the others first, then build: the heap never holds two built
     * slides at once. Everything happens under the LVGL lock, so no frame
     * is drawn in between. Hiding all (not just the previous) also keeps the
     * "two slides drawn together" fix from the 4 h run. */
    for (int i = 1; i <= SLIDE_COUNT; i++) {
        if (i != id && s_slide_obj[i]) {
            lv_obj_add_flag(s_slide_obj[i], LV_OBJ_FLAG_HIDDEN);
            slide_drop(i);
        }
    }
    if (!slide_build(id)) {
        /* Out of memory (e.g. mid-TLS): fall back to the resident clock
         * rather than leave nothing on screen and retry every tick. */
        id = 1;
        slide_build(1);
    }

    lv_obj_t *obj = s_slide_obj[id];
    /* No move_foreground: slides are siblings below the overlay and the boot
     * screen. Raising the slide here buried the boot animation under the
     * clock (it played invisibly), and only one slide is visible anyway. */
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_HIDDEN);
    update_slide(id, st);
    if (id == 1) {
        clock_enter((clock_slide_t *)s_slide[1]);   /* no hub header: its own glide */
    }

    s_current = id;
    if (s_hub[id]) {
        int nx = next_slide(id);
        lv_obj_t *next = lv_obj_get_child(s_hub[id], 1);
        if (next) {
            char t[24];
            lv_label_set_text(next, nx != id ? hub_name(nx, t, sizeof(t)) : "");
        }
        anim(s_hub[id], x_cb, 6 + 90, 6, 380, lv_anim_path_ease_out, NULL);
        content_glide(id);
    }

    if (id >= 9 && id <= 12) {
        char led[16];
        if (card_led(id - 9, led, sizeof(led))[0]) {
            ui_slide_led(led);
        }
    }

    s_started_us = esp_timer_get_time();
    app_state_set_slide(id, slide_name_for(id));
}

/* ---- showcase ------------------------------------------------------------
 * POST /cmd {"showcase":true}: 3-2-1, boot animation, every slide with a
 * matching ring effect, a demo quake alert, a ring-effects scene, then
 * "thank you!". Pad tap or {"showcase":false} stops it. One temporary
 * full-screen panel draws the countdown / ring / thanks scenes and is deleted
 * at the end. */
typedef enum { SC_COUNT, SC_BOOT, SC_SLIDE, SC_ALERT, SC_RING, SC_THANKS } sc_kind_t;
typedef struct { sc_kind_t kind; int slide; uint16_t ms; const char *led; } sc_step_t;
static const sc_step_t k_show[] = {
    { SC_COUNT,  0, 3000, "breathe" },
    { SC_BOOT,   0, 3800, NULL },
    { SC_SLIDE,  1, 4500, "rainbow" },
    { SC_SLIDE,  2, 4500, "ocean" },
    { SC_SLIDE,  3, 4500, "plasma" },
    { SC_SLIDE,  4, 4500, "ripple" },
    { SC_ALERT,  0, 5000, "breathe" },
    { SC_SLIDE,  5, 4000, "lighthouse" },
    { SC_SLIDE,  7, 4000, "twinkle" },
    { SC_SLIDE,  6, 4000, "breathe" },
    { SC_SLIDE,  9, 4000, "aurora" },
    { SC_SLIDE, 10, 4000, "comet" },
    { SC_SLIDE, 11, 4000, "ripple" },
    { SC_SLIDE, 12, 4000, "candle" },
    { SC_RING,   0, 9000, NULL },
    { SC_THANKS, 0, 6500, "colorloop" },
};
#define SC_STEPS ((int)(sizeof(k_show) / sizeof(k_show[0])))
static const char *const k_ring_demo[] = { "aurora", "fire", "comet", "plasma", "ripple", "candle", "freqmatrix" };

static volatile bool s_sc_req, s_sc_stop;
static int s_sc_step = -1;
static int64_t s_sc_t0;
static lv_obj_t *s_sc_panel, *s_sc_big, *s_sc_title, *s_sc_sub, *s_sc_fx;

void ui_showcase(bool on) { if (on) s_sc_req = true; else s_sc_stop = true; }
bool ui_showcase_active(void) { return s_sc_step >= 0; }

#define DEMO_CITY "New York"
#define DEMO_LAT 40.71
#define DEMO_LON (-74.01)

const char *ui_city(void) { return ui_showcase_active() ? DEMO_CITY : g_cfg.city; }
double ui_home_lat(void) { return ui_showcase_active() ? DEMO_LAT : g_cfg.home_lat; }
double ui_home_lon(void) { return ui_showcase_active() ? DEMO_LON : g_cfg.home_lon; }

/* During the showcase the distance and bearing are made up: stable per
 * event (hashed from its id), 800 to 14,000 km, never "nearby". A real
 * distance, even from the demo city, could be combined with the place name to
 * work back to where the clock lives. */
static uint32_t quake_hash(const quake_info_t *q)
{
    uint32_t h = 2166136261u;
    for (const char *c = q->id; *c; c++) {
        h = (h ^ (uint8_t)*c) * 16777619u;
    }
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    return h;
}

int ui_quake_km(const quake_info_t *q)
{
    if (!ui_showcase_active()) {
        return q->distance_km;
    }
    return 800 + (int)(quake_hash(q) % 13201u);
}

double ui_quake_bearing(const quake_info_t *q)
{
    if (ui_showcase_active()) {
        return (double)((quake_hash(q) >> 16) % 360u);
    }
    double p1 = ui_home_lat() * M_PI / 180.0, p2 = q->lat * M_PI / 180.0;
    double dl = (q->lon - ui_home_lon()) * M_PI / 180.0;
    double b = atan2(sin(dl) * cos(p2), cos(p1) * sin(p2) - sin(p1) * cos(p2) * cos(dl)) * 180.0 / M_PI;
    return b < 0 ? b + 360.0 : b;
}

static void sc_panel(bool show)
{
    if (show && !s_sc_panel) {
        s_sc_panel = lv_obj_create(s_root);
        theme_style_screen(s_sc_panel);
        lv_obj_set_size(s_sc_panel, SCREEN_W, SCREEN_H);
        s_sc_big = lv_label_create(s_sc_panel);
        theme_style_label(s_sc_big, &clock_96, C_TEXT);
        s_sc_title = lv_label_create(s_sc_panel);
        theme_style_label(s_sc_title, &hub_44, C_TEXT);
        s_sc_sub = lv_label_create(s_sc_panel);
        theme_style_label(s_sc_sub, &body_18, C_MUTED);
        lv_obj_set_width(s_sc_sub, SCREEN_W - 24);
        lv_obj_set_style_text_align(s_sc_sub, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_long_mode(s_sc_sub, LV_LABEL_LONG_WRAP);
        s_sc_fx = lv_label_create(s_sc_panel);
        theme_style_label(s_sc_fx, &title_24, C_ACCENT);
        theme_accent_text(s_sc_fx);
        lv_obj_set_width(s_sc_fx, SCREEN_W);
        lv_obj_set_style_text_align(s_sc_fx, LV_TEXT_ALIGN_CENTER, 0);
    }
    if (s_sc_panel) {
        if (show) { lv_obj_clear_flag(s_sc_panel, LV_OBJ_FLAG_HIDDEN); lv_obj_move_foreground(s_sc_panel); }
        else lv_obj_add_flag(s_sc_panel, LV_OBJ_FLAG_HIDDEN);
    }
}

/* Fixed vertical slots (centre-aligning multi-line labels made them grow
 * into each other): big numeral, title, subtitle, accent effect name. */
static void sc_text(const char *big, const char *title, const char *sub)
{
    bool has_big = big && big[0];
    lv_label_set_text(s_sc_big, big ? big : "");
    lv_label_set_text(s_sc_title, title ? title : "");
    lv_label_set_text(s_sc_sub, sub ? sub : "");
    lv_label_set_text(s_sc_fx, "");
    lv_obj_align(s_sc_big, LV_ALIGN_TOP_MID, 0, 40);
    lv_obj_align(s_sc_title, LV_ALIGN_TOP_MID, 0, has_big ? 170 : 104);
    lv_obj_align(s_sc_sub, LV_ALIGN_TOP_MID, 0, has_big ? 228 : 164);
    lv_obj_align(s_sc_fx, LV_ALIGN_TOP_MID, 0, 214);
}

static void sc_end(const app_state_t *st)
{
    s_sc_step = -1;
    led_override(NULL);
    overlay_hide(s_overlay);
    s_offline_shown = false;
    if (s_sc_panel) { lv_obj_delete(s_sc_panel); s_sc_panel = NULL; }
    build_order(st);
    show_slide(s_order_n > 0 ? s_order[0] : 1, st);
}

static void sc_enter(int i, const app_state_t *st)
{
    /* app-fed slides with nothing to show (no focus session, PC off, no
     * card) are skipped */
    while (i < SC_STEPS - 1 && k_show[i].kind == SC_SLIDE && !slide_has_data(k_show[i].slide, st)) {
        i++;
    }
    const sc_step_t *k = &k_show[i];
    s_sc_step = i;
    s_sc_t0 = esp_timer_get_time();
    ESP_LOGI("showcase", "step %d/%d", i + 1, SC_STEPS);
    led_override(k->led);
    overlay_hide(s_overlay);
    switch (k->kind) {
    case SC_COUNT:
        sc_panel(true);
        sc_text("3", "showcase", "desk clock by onbot");
        break;
    case SC_BOOT:
        sc_panel(false);
        boot_create(s_root);
        led_set_boot_anim(true);
        break;
    case SC_SLIDE:
        sc_panel(false);
        show_slide(k->slide, st);
        break;
    case SC_ALERT: {
        sc_panel(false);
        static app_state_t fake;
        fake = *st;
        memset(&fake.quake, 0, sizeof(fake.quake));
        fake.quake.valid = true;
        fake.quake.mag = 5.4f;
        fake.quake.est_mmi = 6;
        fake.quake.distance_km = 42;
        fake.quake.depth_km = 10;
        fake.quake.age_s = 60;
        fake.quake.lat = (float)(DEMO_LAT + 0.3);
        fake.quake.lon = (float)(DEMO_LON + 0.25);
        snprintf(fake.quake.place, sizeof(fake.quake.place), "Demo: 42 km NE of %s", DEMO_CITY);
        overlay_show_alert(s_overlay, &fake);
        break;
    }
    case SC_RING:
        sc_panel(true);
        sc_text("", "ring", "our own effects for a 7-LED ring");
        break;
    case SC_THANKS:
        sc_panel(true);
        sc_text("", "thank you!", "desk clock \xC2\xB7 by onbot");
        break;
    }
}

/* returns true while the showcase owns the screen */
static bool sc_tick(const app_state_t *st, bool once_a_second)
{
    if (s_sc_req) {
        s_sc_req = false;
        sc_enter(0, st);
    }
    if (s_sc_step < 0) return false;
    if (s_sc_stop || s_tap) {
        s_sc_stop = false;
        s_tap = false;
        sc_end(st);
        return false;
    }
    const sc_step_t *k = &k_show[s_sc_step];
    int el = (int)((esp_timer_get_time() - s_sc_t0) / 1000);
    if (k->kind == SC_COUNT) {
        static const char *const n[3] = { "3", "2", "1" };
        int i = el / 1000;
        if (i < 3) lv_label_set_text(s_sc_big, n[i]);
    } else if (k->kind == SC_RING) {
        int i = (el / 1500) % (int)(sizeof(k_ring_demo) / sizeof(k_ring_demo[0]));
        led_override(k_ring_demo[i]);
        lv_label_set_text(s_sc_fx, k_ring_demo[i]);
    } else if (k->kind == SC_SLIDE && once_a_second) {
        update_slide(k->slide, st);
    }
    if (el >= k->ms) {
        if (s_sc_step + 1 < SC_STEPS) sc_enter(s_sc_step + 1, st);
        else sc_end(st);
    }
    return s_sc_step >= 0;
}

static int next_slide(int current)
{
    if (s_order_n == 0) {
        return 1;
    }
    for (int i = 0; i < s_order_n; i++) {
        if (s_order[i] == current) {
            return s_order[(i + 1) % s_order_n];
        }
    }
    return s_order[0];
}

/* Wallpaper rotation (config wall_rotate_min): next saved picture every N
 * minutes. Only the live selection changes; NVS keeps the chosen one. */
static void wall_rotate(void)
{
    static int64_t last;
    int64_t now = esp_timer_get_time();
    if (g_cfg.wall_rotate_min <= 0) {
        last = now;
        return;
    }
    if (now - last < (int64_t)g_cfg.wall_rotate_min * 60 * 1000000) {
        return;
    }
    last = now;
    int n = wallpaper_count();
    for (int k = 1; k <= n; k++) {
        int i = (g_cfg.wallpaper_index + k) % n;
        if (wallpaper_present(i)) {
            if (i != g_cfg.wallpaper_index) {
                g_cfg.wallpaper_index = i;
                wallpaper_select(i);
            }
            return;
        }
    }
}

static void tick_cb(lv_timer_t *timer)
{
    (void)timer;
    hangwd_ui_beat();
    static int tick;
    bool once_a_second = (tick++ % 10) == 0;
    if (once_a_second) {
        wall_rotate();
    }

    /* static: app_state_t is large and the LVGL task stack is tight */
    static app_state_t st;
    app_state_copy(&st);
    int64_t now = esp_timer_get_time();

    /* Day/night backlight (quiet hours), in every state incl. boot/overlays. */
    if (once_a_second) {
        static int last_accent = -1;
        if (g_cfg.accent_rgb != last_accent) {
            last_accent = g_cfg.accent_rgb;
            theme_apply_accent();
        }
        system_sample();
        if (wallpaper_generation() != s_wall_gen) {
            s_wall_gen = wallpaper_generation();
            backdrop_refresh(s_backdrop[s_current]);
        }
        /* price alert from POST /stocks: blink the ring 10 s, then give the
         * ring back to whoever had it */
        if (feeds_alert_take()) {
            led_override("flash");
            s_alert_until_us = now + 10LL * 1000000;
        } else if (s_alert_until_us && now >= s_alert_until_us) {
            s_alert_until_us = 0;
            led_override(s_led_owner ? s_led_mode : NULL);
        }
        /* invariant: exactly one slide visible */
        for (int i = 1; i <= SLIDE_COUNT; i++) {
            if (s_slide_obj[i] && i != s_current &&
                !lv_obj_has_flag(s_slide_obj[i], LV_OBJ_FLAG_HIDDEN)) {
                lv_obj_add_flag(s_slide_obj[i], LV_OBJ_FLAG_HIDDEN);
                s_vis_fixes++;
            }
        }
        backlight_set(config_quiet_now() ? g_cfg.bl_night : g_cfg.bl_day, 1500);
    }

    /* Boot screen holds for at least 3 s (the logo finishes drawing at
     * ~1.6 s), then leaves as soon as Wi-Fi is up, or after 9 s regardless
     * so the provisioning/offline overlay can take over. */
    if (sc_tick(&st, once_a_second) && !boot_active()) {
        return;
    }
    if (s_boot_req && !boot_active()) {
        s_boot_req = false;
        boot_create(s_root);
        led_set_boot_anim(true);
    }
    if (boot_active()) {
        /* Hold the boot screen until the first lap of slides has its data:
         * Wi-Fi, the time and the weather (at least 3.5 s, at most 15 s).
         * Leaving at the first sign of Wi-Fi made the first lap skip
         * weather and quakes and race through the rest. Without Wi-Fi
         * after 9 s, step aside so the recovery screen can take over. */
        int up_ms = boot_elapsed_ms();
        bool online = st.net == NET_ONLINE;
        bool timed = time_is_synced();
        bool ready = online && timed && st.weather.valid;
        bool recovery = wifi_in_recovery();
        int fails = wifi_fail_count();
        char status[48];
        if (recovery) {
            snprintf(status, sizeof(status), "Wi-Fi failed, opening setup");
        } else if (!online && fails > 0) {
            snprintf(status, sizeof(status), "Wi-Fi attempt %d of %d failed, retrying", fails,
                     WIFI_RECOVERY_AFTER);
        } else {
            snprintf(status, sizeof(status), "%s", !online ? "connecting to Wi-Fi" :
                     !timed ? "setting the clock" : !st.weather.valid ? "loading weather" : "ready");
        }
        boot_set_status(status);
        /* Leave when the first lap has its data (>= 3.5 s), or once online
         * for 15 s, or the moment recovery starts. Without Wi-Fi it stays
         * here through the attempts (60 s cap) instead of dropping to
         * slides with no data. */
        bool leave = (up_ms >= 3500 && ready) || (online && up_ms >= 15000) ||
                     (recovery && up_ms >= 2000) || up_ms >= 60000;
        if (leave) {
            boot_finish();
            led_set_boot_anim(false);
            /* The clock slide was built behind the boot screen, so its dwell
             * clock had been running all along and the first tick after boot
             * skipped straight to the next slide. Start its turn now. */
            s_started_us = now;
        } else {
            return;
        }
    }

    /* INTERRUPT owns the panel for its hold time. */
    if (st.alert.active) {
        if (now >= st.alert.until_us) {
            app_state_dismiss_alert();
            s_alert_shown = false;
            return;
        }
        if (once_a_second || !s_alert_shown) {
            overlay_show_alert(s_overlay, &st);
            s_alert_shown = true;
        }
        return;
    }
    s_alert_shown = false;

    if (st.net != NET_ONLINE) {
        if (s_tap) {               /* pad while offline: retry right now */
            s_tap = false;
            wifi_retry_now();
        }
        /* first offline tick (e.g. straight after the boot screen) shows the
         * panel at once, so no slide flashes; then once a second */
        if (once_a_second || !s_offline_shown) {
            s_offline_shown = true;
            if (wifi_in_recovery()) {
                overlay_show_provision(s_overlay, &st);
            } else {
                overlay_show_standby(s_overlay, &st);
            }
        }
        return;
    }

    if (s_pair_off) {
        s_pair_off = false;
        s_pair_until = 0;
        s_pair_auto_done = true;
    }
    if (s_pair_req) {
        s_pair_req = false;
        s_pair_until = now + 120LL * 1000000;
    }
    /* automatic Pair Mode: once per clock (first 10 minutes after setup),
     * remembered in NVS so a clock used without the app never sees it again */
    bool auto_pair = !g_cfg.paired && !g_cfg.pair_offered && !s_pair_auto_done;
    if (auto_pair && now >= 600LL * 1000000) {
        auto_pair = false;
        s_pair_auto_done = true;
        g_cfg.pair_offered = true;
        config_save();
    }
    if (now < s_pair_until || auto_pair) {
        if (s_tap || s_hold) {
            s_tap = s_hold = false;
            s_pair_until = 0;
            if (auto_pair) {
                s_pair_auto_done = true;
                g_cfg.pair_offered = true;
                config_save();
            }
        } else {
            if (once_a_second || !overlay_pair_shown(s_overlay)) {
                overlay_show_pair(s_overlay, &st);
            }
            return;
        }
    }

    overlay_hide(s_overlay);

    /* foil pad */
    if (s_hold) {
        s_hold = false;
        if (st.slide_pin != 0 || st.pin_until_us > now) {
            app_state_pin_slide(0, 0);               /* unpin: resume rotation */
        } else {
            app_state_pin_slide(s_current, 600);     /* hold: keep this slide 10 min */
        }
    }
    /* Focus session: the clock runs the pomodoro, the ring shows progress
     * and the focus slide stays up (an app pin still wins). */
    pomo_t pomo;
    feeds_pomo_get(&pomo);
    if (once_a_second) {
        pomo_event_t ev = feeds_pomo_tick();
        feeds_pomo_get(&pomo);
        if (ev != POMO_EV_NONE) {
            led_override("flash");                  /* phase over: flash 5 s */
            s_alert_until_us = now + 5LL * 1000000;
            led_set_pixels(NULL, 0);
        } else if (pomo_active(&pomo) && !s_alert_until_us) {
            uint8_t px[21] = { 0 };
            uint32_t c = focus_phase_color(&pomo);
            int lit = (pomo_progress_pct(&pomo, feeds_now_s()) * 7 + 99) / 100;
            for (int i = 0; i < 7; i++) {
                int k = i < lit ? (pomo.paused ? 40 : 160) : 12;   /* of 255 */
                px[i * 3 + 0] = (uint8_t)(((c >> 16) & 0xFF) * k / 255);
                px[i * 3 + 1] = (uint8_t)(((c >> 8) & 0xFF) * k / 255);
                px[i * 3 + 2] = (uint8_t)((c & 0xFF) * k / 255);
            }
            led_set_pixels(px, 2500);
        }
    }
    if (s_tap) {
        s_tap = false;
        if (pomo_active(&pomo)) {
            static const char *const act[] = { "{\"action\":\"pause\"}", "{\"action\":\"resume\"}" };
            feeds_pomo_cmd(act[pomo.paused ? 1 : 0]);
            update_slide(s_current, &st);
            return;
        }
        build_order(&st);
        show_slide(next_slide(s_current), &st);
        return;
    }
    /* keep music on screen while it plays (config music_hold) */
    bool music_hold = g_cfg.music_hold && st.media.playing && !pomo_active(&pomo) && st.slide_pin == 0;
    bool was_lyrics = s_lyrics_view;
    s_lyrics_view = s_current == 3 &&
                    (music_hold || st.slide_pin == 3 || (st.slide_pin == 0 && st.pin_until_us > now));
    if (was_lyrics && !s_lyrics_view) {
        /* lyric lines (~9 KB) are only sent for this view: free them now */
        feeds_text_put(TEXT_LYRIC, NULL, 0);
        feeds_text_put(TEXT_NEXT, NULL, 0);
        media_text_sync();
    }
    if (music_hold) {
        if (s_current != 3) {
            build_order(&st);
            show_slide(3, &st);
        }
        if (once_a_second) {
            update_slide(3, &st);
        }
        return;
    }
    if (pomo_active(&pomo) && st.slide_pin == 0) {
        if (s_current != 6) {
            build_order(&st);
            show_slide(6, &st);
        }
        if (once_a_second) {
            update_slide(6, &st);
        }
        return;
    }

    build_order(&st);
    if (s_order_n > 0 && s_current == 0) {
        show_slide(s_order[0], &st);
        return;
    }

    if (st.slide_pin != 0) {
        if (st.pin_until_us > 0 && now >= st.pin_until_us) {
            /* The pin expired - resume rotation instead of freezing forever. */
            app_state_pin_slide(0, 0);
            st.slide_pin = 0;
            st.pin_until_us = 0;
        } else {
            if (st.slide_pin != s_current) {
                show_slide(st.slide_pin, &st);
            }
        }
    }
    if (st.slide_pin == 0) {
        if (st.pin_until_us > now) {
            /* touch pin: keep the current slide */
        } else {
            int dwell_s = dwell_for(s_current);
            if ((now - s_started_us) / 1000000 >= dwell_s) {
                show_slide(next_slide(s_current), &st);
            }
        }
    }

    if (once_a_second) {
        update_slide(s_current, &st);
        if (s_current == 3 && art_generation() != s_last_art_gen) {
            s_last_art_gen = art_generation();
            update_slide(3, &st);
        }
    }
}

void ui_init(void)
{
    lvgl_port_lock(0);

    s_root = lv_screen_active();
    theme_style_screen(s_root);
    lv_obj_set_style_bg_color(s_root, theme_color(C_BG), 0);

    slide_build(1);                 /* resident; the rest are built on demand */
    s_overlay = overlay_create(s_root);
    boot_create(s_root);
    led_set_boot_anim(true);
    /* panel was kept dark through its power-on garbage; fade in with the logo */
    backlight_set(config_quiet_now() ? g_cfg.bl_night : g_cfg.bl_day, 400);

    s_current = 0;
    s_last_art_gen = art_generation();

    app_state_t st;
    app_state_copy(&st);
    build_order(&st);
    show_slide(s_order[0], &st);

    lv_timer_create(tick_cb, 100, NULL);

    lvgl_port_unlock();
}

void ui_art_updated(void)
{
    /* The 1 Hz tick notices the generation change; this exists so the HTTP
     * handler can hint without touching LVGL from another task. */
}
