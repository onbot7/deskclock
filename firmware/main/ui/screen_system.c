#include "ui_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "config.h"
#include "diag.h"
#include "version.h"
#include "wifi.h"

/* Slide 5, "system": Zune "about this device" list. Accent caps kickers
 * over white values, plus a Wi-Fi RSSI line graph sampled once a second
 * whether or not the slide is on screen (system_sample, from ui.c). */

#define SPARK_N 40
#define SPARK_H 30

struct system_slide {
    chrome_t chrome;
    lv_obj_t *mem;
    lv_obj_t *mem2;
    lv_obj_t *restart;
    lv_obj_t *wifi;
    lv_obj_t *spark;
    lv_point_precise_t pts[40];         /* SPARK_N; lv_line keeps a pointer */
    lv_obj_t *up;
    lv_obj_t *fw;
    lv_obj_t *ring;
};

#define SPARK_W (SPARK_N * 5)
_Static_assert(SPARK_N == 40, "pts[] in system_slide is sized for 40 samples");
/* history survives the slide being rebuilt (slides are built on demand);
 * cleared to "no signal" once at boot only */
static int8_t s_rssi[SPARK_N] = { [0 ... SPARK_N - 1] = -100 };
static int s_rssi_head;

void system_sample(void)
{
    int r = wifi_rssi();
    s_rssi[s_rssi_head] = (int8_t)(r < -100 ? -100 : (r > 0 ? 0 : r));
    s_rssi_head = (s_rssi_head + 1) % SPARK_N;
}

static lv_obj_t *value(lv_obj_t *parent, int y, const lv_font_t *f, uint32_t col)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, "");
    lv_obj_set_pos(l, 12, y);
    lv_obj_set_width(l, SCREEN_W - 24);
    lv_label_set_long_mode(l, LV_LABEL_LONG_SCROLL_CIRCULAR);
    theme_style_label(l, f, col);
    return l;
}

system_slide_t *system_create(lv_obj_t *parent)
{
    system_slide_t *s = calloc(1, sizeof(*s));
    if (!s) {
        return NULL;
    }

    theme_kicker(parent, 12, 54, "MEMORY");
    s->mem = value(parent, 74, &body_18, C_TEXT);
    s->mem2 = value(parent, 94, &tiny_12, C_MUTED);
    s->restart = value(parent, 108, &tiny_12, C_MUTED);

    theme_kicker(parent, 12, 128, "WI-FI");
    s->wifi = value(parent, 142, &body_18, C_TEXT);
    /* one antialiased polyline: no pixel buffer, no 40 bar objects */
    s->spark = lv_line_create(parent);
    lv_obj_set_pos(s->spark, 12, 166);
    lv_obj_set_size(s->spark, SPARK_W, SPARK_H);
    lv_obj_set_style_line_width(s->spark, 2, 0);
    lv_obj_set_style_line_rounded(s->spark, true, 0);

    theme_kicker(parent, 12, 204, "UPTIME");
    s->up = value(parent, 218, &body_18, C_TEXT);

    theme_kicker(parent, 12, 246, "FIRMWARE");
    s->fw = value(parent, 260, &small_14, C_TEXT);
    s->ring = value(parent, 280, &small_14, C_MUTED);

    chrome_create(parent, &s->chrome, CHROME_NONE);
    return s;
}

void system_update(system_slide_t *s, const app_state_t *st)
{
    if (!s) {
        return;
    }
    size_t free_b = heap_caps_get_free_size(MALLOC_CAP_8BIT);
    size_t min_b = heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT);
    size_t big = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
    size_t dma = heap_caps_get_free_size(MALLOC_CAP_DMA);
    ui_label_fmt(s->mem, "%u KB free", (unsigned)(free_b / 1024));
    (void)dma;
    ui_label_fmt(s->mem2, "lowest %u KB \xC2\xB7 block %u KB",
                          (unsigned)(min_b / 1024), (unsigned)(big / 1024));
    unsigned crashes = (unsigned)diag_crashes();
    ui_label_fmt(s->restart, "restart: %s \xC2\xB7 boot %u \xC2\xB7 %u crash%s",
                          diag_reset_str(), (unsigned)diag_boots(), crashes, crashes == 1 ? "" : "es");

    if (st->net == NET_ONLINE) {
        ui_label_fmt(s->wifi, "%d dBm \xC2\xB7 %s", wifi_rssi(), wifi_ssid());
    } else {
        lv_label_set_text(s->wifi, "offline");
    }
    for (int i = 0; i < SPARK_N; i++) {
        int v = s_rssi[(s_rssi_head + i) % SPARK_N];
        /* -90 dBm at the bottom, -30 dBm at the top; 1 px margin for the stroke */
        float f = (float)(v + 90) / 60.0f;
        f = f < 0 ? 0 : (f > 1 ? 1 : f);
        s->pts[i].x = (lv_value_precise_t)(1 + (float)i * (SPARK_W - 3) / (SPARK_N - 1));
        s->pts[i].y = (lv_value_precise_t)(SPARK_H - 2 - f * (SPARK_H - 3));
    }
    lv_obj_set_style_line_color(s->spark, theme_color(C_ACCENT), 0);
    lv_line_set_points(s->spark, s->pts, SPARK_N);

    int64_t up = (esp_timer_get_time() - st->boot_us) / 1000000;
    int d = (int)(up / 86400), h = (int)(up % 86400 / 3600), m = (int)(up % 3600 / 60);
    if (d > 0) {
        ui_label_fmt(s->up, "%d d %d h %d min", d, h, m);
    } else if (h > 0) {
        ui_label_fmt(s->up, "%d h %d min", h, m);
    } else {
        ui_label_fmt(s->up, "%d min %d s", m, (int)(up % 60));
    }

    ui_label_fmt(s->fw, "%s \xC2\xB7 %s", FW_VERSION, wifi_ip());
    ui_label_fmt(s->ring, "ring: %s / %s", g_cfg.led_mode, g_cfg.led_palette);

    chrome_update(&s->chrome, "sys", esp_timer_get_time(), wifi_rssi(), st->net == NET_ONLINE);
}
