#include "led.h"

#include <math.h>
#include <string.h>
#include <stdio.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "led_strip.h"
#include "app_state.h"
#include "config.h"
#include "art.h"
#include "feeds_store.h"
#include "led_fx.h"

/* The ring's driver: picks what to show each 20 ms frame (boot, alerts,
 * PixelForge, the effect), gathers the effect's inputs and sends the frame.
 * The effects themselves are pure math in led_fx.c (host-tested). */

static const char *TAG = "led";

#define LED_GPIO    4

static led_strip_handle_t s_strip;

/* PixelForge: a 7-pixel image override, kept in RAM and expiring on its own. */
static uint8_t s_pixel_rgb[LED_COUNT][3];
static int64_t s_pixel_until_us;

void led_set_pixels(const uint8_t *rgb21, uint32_t duration_ms)
{
    if (!rgb21) {
        s_pixel_until_us = 0;
        return;
    }
    memcpy(s_pixel_rgb, rgb21, LED_COUNT * 3);
    s_pixel_until_us = esp_timer_get_time() + (int64_t)duration_ms * 1000;
}

void led_init(void)
{
    led_fx_gamma_init();
#if CONFIG_DESKCLOCK_QEMU
    s_strip = NULL;
    ESP_LOGI(TAG, "QEMU build: LED ring not emulated");
    return;
#else
    led_strip_config_t strip_cfg = {
        .strip_gpio_num = LED_GPIO,
        .max_leds = LED_COUNT,
        .led_model = LED_MODEL_WS2812,
        .color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_GRB,
        .flags = { .invert_out = false },
    };
    led_strip_rmt_config_t rmt_cfg = {
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = 10 * 1000 * 1000,
        .mem_block_symbols = 128,
        .flags = { .with_dma = false },
    };
    esp_err_t err = led_strip_new_rmt_device(&strip_cfg, &rmt_cfg, &s_strip);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "led_strip init failed: %s", esp_err_to_name(err));
        s_strip = NULL;
        return;
    }
    led_strip_clear(s_strip);
    ESP_LOGI(TAG, "WS2812 ring on GPIO%d, %d px (RMT)", LED_GPIO, LED_COUNT);
#endif
}

static void fill(float out[LED_COUNT][3], float h, float s, float v)
{
    for (int i = 0; i < LED_COUNT; i++) {
        led_fx_hsv(h, s, v, &out[i][0], &out[i][1], &out[i][2]);
    }
}

/* Colour-picker preview (RAM only): while fresh, the ring shows the effect
 * on the "custom" palette with this colour. The app sends it every ~50 ms
 * while a finger drags, so 3 s after the last one is plenty; any saved LED
 * change (/config, led_reset) ends it at once. It used to hold for 10 s and
 * outlive the save, so palette taps right after picking did nothing. */
#define PREVIEW_US (3 * 1000000LL)
static volatile int s_preview_rgb;
static volatile int64_t s_preview_at_us;

void led_preview_color(int rgb)
{
    s_preview_rgb = rgb & 0xFFFFFF;
    s_preview_at_us = esp_timer_get_time();
}

void led_preview_cancel(void)
{
    s_preview_at_us = 0;
}

/* ---- effect catalogue (led_fx.c) ------------------------------------------- */

int led_effect_count(void)
{
    return led_fx_count();
}

const char *led_effect_name(int index)
{
    return led_fx_name(index);
}

bool led_effect_valid(const char *name)
{
    return led_fx_index(name) >= 0;
}

bool led_effect_in_case(const char *name)
{
    return led_effect_valid(name);       /* all of ours read through the diffuser */
}

/* ---- what was last sent (GET /led/state) ----------------------------------- */

static portMUX_TYPE s_state_lock = portMUX_INITIALIZER_UNLOCKED;
static led_state_t s_state;

void led_state_get(led_state_t *out)
{
    taskENTER_CRITICAL(&s_state_lock);
    *out = s_state;
    taskEXIT_CRITICAL(&s_state_lock);
}

static void state_note(const char *mode, const char *palette, bool preview, bool quiet, float ma,
                       uint8_t px[LED_COUNT][3])
{
    taskENTER_CRITICAL(&s_state_lock);
    snprintf(s_state.mode, sizeof(s_state.mode), "%s", mode);
    snprintf(s_state.palette, sizeof(s_state.palette), "%s", palette);
    s_state.preview = preview;
    s_state.quiet = quiet;
    s_state.ma = ma;
    memcpy(s_state.px, px, sizeof(s_state.px));
    taskEXIT_CRITICAL(&s_state_lock);
}

/* ---- song inputs ------------------------------------------------------------ */

/* the playback position now, extrapolated from the phone's last report */
static uint32_t media_pos(const media_info_t *m)
{
    int64_t pos = m->position_ms;
    if (m->pos_ts_us > 0) {
        pos += (int64_t)((esp_timer_get_time() - m->pos_ts_us) / 1000 * (m->rate > 0 ? m->rate : 1.0f));
    }
    return (uint32_t)(pos < 0 ? 0 : pos);
}

static void gather(const app_state_t *st, int custom_rgb, led_fx_in_t *in)
{
    memset(in, 0, sizeof(*in));
    in->custom_rgb = custom_rgb;
    in->album_n = art_palette(in->album_h, in->album_s);
    in->playing = st->media.playing;
    in->since_sec = in->since_line = in->since_beat = UINT32_MAX;
    if (in->playing) {
        song_sample_t s;
        feeds_song_sample(media_pos(&st->media), &s);
        in->song_map = s.map;
        in->song_key = s.key;
        in->song_prev = s.prev_key;
        in->since_sec = s.since_sec;
        in->since_line = s.since_line;
        in->since_beat = s.since_beat;
        in->beat_ms = s.beat_ms;
        in->beat_n = s.beat_n;
    }
}

/* ---- boot animation ------------------------------------------------------ */

static char s_override[16];

void led_override(const char *mode)
{
    snprintf(s_override, sizeof(s_override), "%s", mode ? mode : "");
}

static volatile bool s_boot_anim;
static int64_t s_boot_started_us;

void led_set_boot_anim(bool on)
{
    if (on && !s_boot_anim) {
        s_boot_started_us = esp_timer_get_time();
    }
    s_boot_anim = on;
}

/* Boot flavours. All run in the Metro accent colour except "spectrum".
 * Each is a pure function of boot time tb (s) plus a phase accumulator. */
static const char *const s_boot_modes[] = {
    "comet", "bloom", "spectrum", "pulse", "orbit", "ignite",
    "sunrise", "radar", "rain", "pendulum", "galaxy", "fill", "off",
};

int led_boot_mode_count(void)
{
    return (int)(sizeof(s_boot_modes) / sizeof(s_boot_modes[0]));
}

const char *led_boot_mode_name(int i)
{
    return (i >= 0 && i < led_boot_mode_count()) ? s_boot_modes[i] : "";
}

bool led_boot_mode_valid(const char *name)
{
    for (int i = 0; i < led_boot_mode_count(); i++) {
        if (strcmp(name, s_boot_modes[i]) == 0) {
            return true;
        }
    }
    return false;
}

static void put(float px[LED_COUNT][3], int i, const float c[3], float v)
{
    px[i][0] = c[0] * v;
    px[i][1] = c[1] * v;
    px[i][2] = c[2] * v;
}

static float tail(float d, float len)
{
    float v = d < len ? 1.0f - d / len : 0.0f;
    return v * v;
}

static void fx_boot(float *phase, float dt, float px[LED_COUNT][3])
{
    float tb = (esp_timer_get_time() - s_boot_started_us) / 1e6f;
    uint32_t rgb = (uint32_t)g_cfg.accent_rgb;
    const float acc[3] = { ((rgb >> 16) & 0xFF) / 255.0f,
                           ((rgb >> 8) & 0xFF) / 255.0f,
                           (rgb & 0xFF) / 255.0f };
    const float n = (float)LED_COUNT;
    float fade = fminf(tb / 0.4f, 1.0f) * 0.7f;   /* never a power-on flash */
    const char *m = g_cfg.boot_led;

    if (strcmp(m, "off") == 0) {
        memset(px, 0, sizeof(float) * LED_COUNT * 3);
    } else if (strcmp(m, "bloom") == 0) {
        /* pixels open one after another around the ring, then breathe */
        for (int i = 0; i < LED_COUNT; i++) {
            float start = 0.12f * i;
            float v = fminf(fmaxf((tb - start) / 0.6f, 0.0f), 1.0f);
            v = v * v * (3.0f - 2.0f * v);
            float breathe = tb > 1.6f ? 0.75f + 0.25f * cosf((tb - 1.6f) * 3.0f) : 1.0f;
            put(px, i, acc, v * breathe * fade + 0.02f);
        }
    } else if (strcmp(m, "spectrum") == 0) {
        /* rainbow that spins up and saturates */
        float ramp = fminf(tb / 3.0f, 1.0f);
        *phase += (40.0f + 320.0f * ramp * ramp) * dt;
        for (int i = 0; i < LED_COUNT; i++) {
            float r, g, b;
            led_fx_hsv(*phase + i * 360.0f / n, 0.4f + 0.6f * ramp, fade, &r, &g, &b);
            px[i][0] = r; px[i][1] = g; px[i][2] = b;
        }
    } else if (strcmp(m, "pulse") == 0) {
        /* heartbeat: lub-dub every second, tightening as boot proceeds */
        float period = fmaxf(1.0f - tb * 0.08f, 0.6f);
        *phase = fmodf(*phase + dt / period, 1.0f);
        float p = *phase;
        float v = expf(-powf((p - 0.08f) / 0.05f, 2)) + 0.6f * expf(-powf((p - 0.30f) / 0.06f, 2));
        for (int i = 0; i < LED_COUNT; i++) {
            put(px, i, acc, fminf(v, 1.0f) * fade + 0.03f);
        }
    } else if (strcmp(m, "orbit") == 0) {
        /* two comets in opposite directions, crossing twice a lap */
        float ramp = fminf(tb / 3.0f, 1.0f);
        *phase = fmodf(*phase + (1.0f + 2.5f * ramp) * n * dt, n);
        for (int i = 0; i < LED_COUNT; i++) {
            float d1 = fmodf(*phase - i + n, n);
            float d2 = fmodf(i - (n - *phase) + 2 * n, n);
            float v = fminf(tail(d1, 2.5f) + tail(d2, 2.5f), 1.0f);
            put(px, i, acc, v * fade + 0.02f);
        }
    } else if (strcmp(m, "ignite") == 0) {
        /* random sparks that thicken until the whole ring is lit */
        float lit = fminf(tb / 2.5f, 1.0f);
        uint32_t frame = (uint32_t)(tb * 25.0f);
        for (int i = 0; i < LED_COUNT; i++) {
            uint32_t h = (frame * 2654435761u) ^ ((uint32_t)i * 40503u);
            h ^= h >> 13; h *= 0x5bd1e995u; h ^= h >> 15;
            float spark = ((h & 0xFF) / 255.0f) < (0.15f + 0.85f * lit) ? 1.0f : 0.1f;
            put(px, i, acc, (lit * 0.6f + spark * 0.4f) * fade + 0.02f);
        }
    } else if (strcmp(m, "sunrise") == 0) {
        /* deep red -> amber -> warm white, rising together over 3 s */
        float k = fminf(tb / 3.0f, 1.0f);
        float r, g, b;
        led_fx_hsv(5.0f + 35.0f * k, 1.0f - 0.75f * k * k, 0.15f + 0.85f * k, &r, &g, &b);
        for (int i = 0; i < LED_COUNT; i++) {
            float shimmer = 0.92f + 0.08f * sinf(tb * 4.0f + i * 1.7f);
            px[i][0] = r * shimmer * fade;
            px[i][1] = g * shimmer * fade;
            px[i][2] = b * shimmer * fade;
        }
    } else if (strcmp(m, "radar") == 0) {
        /* one bright sweep with a long phosphor afterglow, steady 1 rev/s */
        *phase = fmodf(*phase + n * dt, n);
        for (int i = 0; i < LED_COUNT; i++) {
            float d = fmodf(*phase - i + n, n);
            float v = d < 0.6f ? 1.0f : expf(-(d - 0.6f) * 0.9f) * 0.6f;
            put(px, i, acc, v * fade + 0.01f);
        }
    } else if (strcmp(m, "rain") == 0) {
        /* drops land on random pixels and decay; denser as boot proceeds */
        static float level[LED_COUNT];
        uint32_t frame = (uint32_t)(tb * 50.0f);
        float chance = 0.04f + 0.10f * fminf(tb / 3.0f, 1.0f);
        for (int i = 0; i < LED_COUNT; i++) {
            uint32_t h = (frame * 2246822519u) ^ ((uint32_t)i * 3266489917u);
            h ^= h >> 15; h *= 0x2c1b3c6du; h ^= h >> 12;
            if ((h & 0xFFFF) / 65535.0f < chance) level[i] = 1.0f;
            level[i] *= 0.90f;
            put(px, i, acc, level[i] * fade + 0.02f);
        }
    } else if (strcmp(m, "pendulum") == 0) {
        /* a dot swinging back and forth across the ring with easing */
        float pos = (0.5f - 0.5f * cosf(tb * 3.2f)) * (n - 1);
        for (int i = 0; i < LED_COUNT; i++) {
            float d = fabsf(pos - i);
            put(px, i, acc, (d < 1.2f ? 1.0f - d / 1.2f : 0.0f) * fade + 0.02f);
        }
    } else if (strcmp(m, "galaxy") == 0) {
        /* accent and its complement spiralling around each other */
        float rr, gg, bb, h0;
        {   /* accent hue */
            float mx = fmaxf(acc[0], fmaxf(acc[1], acc[2])), mn = fminf(acc[0], fminf(acc[1], acc[2]));
            float d = mx - mn;
            h0 = d < 1e-3f ? 0 : (mx == acc[0] ? 60 * fmodf((acc[1] - acc[2]) / d, 6)
                 : mx == acc[1] ? 60 * ((acc[2] - acc[0]) / d + 2) : 60 * ((acc[0] - acc[1]) / d + 4));
        }
        *phase += (0.8f + 1.2f * fminf(tb / 3.0f, 1.0f)) * dt;
        for (int i = 0; i < LED_COUNT; i++) {
            float a = (float)i / n * 6.2831853f;
            float mix = 0.5f + 0.5f * sinf(a * 2.0f + *phase * 6.2831853f);
            led_fx_hsv(h0 + 180.0f * mix, 0.85f, fade * (0.55f + 0.45f * sinf(a + *phase * 9.0f)), &rr, &gg, &bb);
            px[i][0] = rr; px[i][1] = gg; px[i][2] = bb;
        }
    } else if (strcmp(m, "fill") == 0) {
        /* Metro progress: pixels light one by one, then the whole ring pulses */
        float lit = tb / 2.2f * n;
        for (int i = 0; i < LED_COUNT; i++) {
            float v = fminf(fmaxf(lit - i, 0.0f), 1.0f);
            if (lit >= n) v = 0.75f + 0.25f * cosf((tb - 2.2f) * 5.0f);
            put(px, i, acc, v * fade + 0.02f);
        }
    } else {
        /* "comet": accelerating single comet, 1.5 -> 5 rev/s over 3 s */
        float ramp = fminf(tb / 3.0f, 1.0f);
        *phase = fmodf(*phase + (1.5f + 3.5f * ramp * ramp) * n * dt, n);
        for (int i = 0; i < LED_COUNT; i++) {
            put(px, i, acc, tail(fmodf(*phase - i + n, n), 3.0f) * fade + 0.02f);
        }
    }
}

/* ---- task ---------------------------------------------------------------- */

static void led_task(void *arg)
{
    (void)arg;
    /* Effect time. Accumulated in double and wrapped at 65536 s (~18 h, one
     * phase jump then): as a float growing without bound, t += 0.02 stopped
     * advancing after ~6 days of uptime and every effect froze. */
    double t_acc = 0.0;
    float t = 0.0f;
    float boot_phase = 0.0f;
    const float dt = 0.02f;
    static float px[LED_COUNT][3];   /* static: no stack/heap churn per tick */
    static uint8_t out[LED_COUNT][3];
    static led_fx_in_t in;

    for (;;) {
        app_state_t st;
        app_state_copy(&st);

        float intensity = g_cfg.led_intensity / 255.0f;
        float speed = 0.25f + (g_cfg.led_speed / 255.0f) * 1.75f;
        bool quiet = config_quiet_now();
        if (quiet) {
            intensity *= 0.15f;
        }
        int custom_rgb = g_cfg.led_color;
        int64_t pv = s_preview_at_us;   /* only the HTTP task writes it */
        bool preview = pv > 0 && esp_timer_get_time() - pv < PREVIEW_US;
        if (preview) {
            custom_rgb = s_preview_rgb;
        }
        const char *mode, *palette;
        led_fx_effective(s_override[0] ? s_override : g_cfg.led_mode, g_cfg.led_palette, quiet, preview,
                         &mode, &palette);

        const char *shown = mode;
        if (s_boot_anim) {
            fx_boot(&boot_phase, dt, px);
            shown = "boot";
        } else if (st.alert.active) {     /* not quake.interrupt: that flag outlives the alert */
            fill(px, 33, 1.0f, 0.35f + 0.65f * (0.5f + 0.5f * sinf(t * 3.5f)));
            shown = "alert";
        } else if (st.mode == APP_PROVISION) {
            fill(px, 130, 0.9f, (fmodf(t, 1.0f) < 0.5f) ? 0.7f : 0.02f);
            shown = "provision";
        } else if (st.net != NET_ONLINE) {
            fill(px, 215, 0.9f, 0.08f + 0.32f * (0.5f + 0.5f * sinf(t * 1.2f)));
            shown = "offline";
        } else if (s_pixel_until_us > 0 && esp_timer_get_time() < s_pixel_until_us) {
            for (int i = 0; i < LED_COUNT; i++) {
                px[i][0] = s_pixel_rgb[i][0] / 255.0f;
                px[i][1] = s_pixel_rgb[i][1] / 255.0f;
                px[i][2] = s_pixel_rgb[i][2] / 255.0f;
            }
            shown = "pixels";
        } else {
            s_pixel_until_us = 0;
            if (st.media.playing) {
                intensity = fminf(1.0f, intensity * 1.15f);
            }
            gather(&st, custom_rgb, &in);
            led_fx_render(&in, mode, palette, t, speed, intensity, px);
        }
        float ma = led_fx_output(px, g_cfg.led_max_ma, out);
        if (s_strip) {
            for (int i = 0; i < LED_COUNT; i++) {
                led_strip_set_pixel(s_strip, i, out[i][0], out[i][1], out[i][2]);
            }
            led_strip_refresh(s_strip);
        }
        state_note(shown, palette, preview, quiet, ma, out);

        vTaskDelay(pdMS_TO_TICKS(20));
        t_acc += dt;
        if (t_acc >= 65536.0) {
            t_acc -= 65536.0;
        }
        t = (float)t_acc;
    }
}

void led_start_task(void)
{
    if (!s_strip) {
        return;
    }
    /* core 0, above net (5): slide-change frames on core 1 take up to ~60 ms
     * and used to stall the ring when both shared core 1. */
    xTaskCreatePinnedToCore(led_task, "led", 8192, NULL, 6, NULL, 0);
}
