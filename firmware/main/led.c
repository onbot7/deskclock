#include "led.h"

#include <math.h>
#include <string.h>
#include <stdio.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "led_strip.h"
#include "app_state.h"
#include "config.h"
#include "art.h"
#include "feeds_store.h"

static const char *TAG = "led";

#define LED_COUNT   7
#define LED_GPIO    4
#define LED_MA_PER_CHANNEL 20.0f   /* WS2812, worst case per colour channel */

static led_strip_handle_t s_strip;
static uint8_t s_gamma[256];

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

static void gamma_init(void)
{
    /* WS2812 output is roughly linear in the PWM code, while perception is
     * non-linear. A full 2.2 exponent made the default intensity (128/255)
     * a 22% duty cycle: the ring looked dull and the reds dominated the
     * blues. 1.2 keeps the hue but stays visibly bright. */
    for (int i = 0; i < 256; i++) {
        float v = (float)i / 255.0f;
        s_gamma[i] = (uint8_t)(powf(v, 1.2f) * 255.0f + 0.5f);
    }
}

static void set_pixel(int i, float r, float g, float b)
{
    if (!s_strip) {
        return;
    }
    led_strip_set_pixel(s_strip, i,
                        s_gamma[(uint8_t)(r * 255.0f + 0.5f)],
                        s_gamma[(uint8_t)(g * 255.0f + 0.5f)],
                        s_gamma[(uint8_t)(b * 255.0f + 0.5f)]);
}

void led_init(void)
{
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
    gamma_init();
    ESP_LOGI(TAG, "WS2812 ring on GPIO%d, %d px (RMT)", LED_GPIO, LED_COUNT);
#endif
}

/* ---- colour helpers ------------------------------------------------------ */

/* "custom" palette: effects' saturation is scaled to the picked colour's
 * (set around each effect render; 1 otherwise) */
static float s_sat_scale = 1.0f;

static void hsv2rgb(float h, float s, float v, float *r, float *g, float *b)
{
    s = fminf(1.0f, s * s_sat_scale);
    h = fmodf(h, 360.0f);
    if (h < 0) {
        h += 360.0f;
    }
    float c = v * s;
    float x = c * (1.0f - fabsf(fmodf(h / 60.0f, 2.0f) - 1.0f));
    float m = v - c;
    float rr = 0, gg = 0, bb = 0;
    if (h < 60)       { rr = c; gg = x; }
    else if (h < 120) { rr = x; gg = c; }
    else if (h < 180) { gg = c; bb = x; }
    else if (h < 240) { gg = x; bb = c; }
    else if (h < 300) { rr = x; bb = c; }
    else              { rr = c; bb = x; }
    *r = rr + m;
    *g = gg + m;
    *b = bb + m;
}

static void fill(float out[LED_COUNT][3], float h, float s, float v)
{
    for (int i = 0; i < LED_COUNT; i++) {
        hsv2rgb(h, s, v, &out[i][0], &out[i][1], &out[i][2]);
    }
}

/* the picked colour (config led_color) as hue 0..360 and saturation 0..1 */
static void custom_hs(float *hue, float *sat)
{
    float r = ((g_cfg.led_color >> 16) & 0xFF) / 255.0f, g = ((g_cfg.led_color >> 8) & 0xFF) / 255.0f,
          b = (g_cfg.led_color & 0xFF) / 255.0f;
    float mx = fmaxf(r, fmaxf(g, b)), mn = fminf(r, fminf(g, b)), d = mx - mn;
    float h = 0;
    if (d > 1e-4f) {
        if (mx == r) h = 60.0f * fmodf((g - b) / d, 6.0f);
        else if (mx == g) h = 60.0f * ((b - r) / d + 2.0f);
        else h = 60.0f * ((r - g) / d + 4.0f);
    }
    *hue = h < 0 ? h + 360.0f : h;
    *sat = mx > 1e-4f ? d / mx : 0.0f;
}

/* "album": the cover's main colours; none (grey cover, no art) = accent blue */
static int album_cols(float h[3], float sat[3])
{
    int n = art_palette(h, sat);
    if (n == 0) {
        h[0] = 200.0f, sat[0] = 0.8f, n = 1;
    }
    return n;
}

static void palette_range(const char *palette, float *base, float *span)
{
    if (strcmp(palette, "album") == 0) {
        float h[3], sat[3];
        int n = album_cols(h, sat);
        float a = h[0], b = h[n > 1 ? 1 : 0];
        float d = fmodf(b - a + 540.0f, 360.0f) - 180.0f;    /* shortest way from 1st to 2nd */
        *base = d >= 0 ? a : a + d;
        *span = fabsf(d) < 24.0f ? 24.0f : fabsf(d);
        if (fabsf(d) < 24.0f) *base = a - 12.0f;
    } else if (strcmp(palette, "custom") == 0) {
        float h, sat;
        custom_hs(&h, &sat);
        *base = h - 12.0f;          /* single-colour effects use base + span/2: exactly h */
        *span = 24.0f;
    } else if (strcmp(palette, "warm") == 0) {
        *base = 0; *span = 55;
    } else if (strcmp(palette, "cool") == 0) {
        *base = 165; *span = 115;
    } else if (strcmp(palette, "forest") == 0) {
        *base = 80; *span = 70;
    } else {
        *base = 0; *span = 360;
    }
}

static float frac(float x)
{
    return x - floorf(x);
}

static float triangle(float x)
{
    float p = frac(x);
    return p < 0.5f ? p * 2.0f : 2.0f - p * 2.0f;
}

static float hash1(int n)
{
    uint32_t x = (uint32_t)n * 2654435761u;
    x ^= x >> 15;
    return (x & 0xffff) / 65535.0f;
}

/* ---- effects ------------------------------------------------------------- */
/* Our own set, written for a 7-pixel ring under a diffuser (ideas inspired by
 * WLED's catalogue, no code from it). Each is a pure function of time t (s),
 * speed sp, intensity v and the palette's hue range. */

typedef void (*effect_fn)(const char *palette, float t, float speed,
                          float intensity, float out[LED_COUNT][3]);

#define E(name, fn) { name, fn }
#define RGB(i) &o[i][0], &o[i][1], &o[i][2]

/* ring distance between pixel i and a fractional position, 0..3.5 */
static float ring_d(int i, float pos)
{
    float d = fabsf(fmodf((float)i - pos + LED_COUNT * 8.0f, (float)LED_COUNT));
    return fminf(d, LED_COUNT - d);
}

/* smooth value noise in 0..1 (seeded by k), for flicker */
static float vnoise(float x, int k)
{
    int i = (int)floorf(x);
    float f = x - i, u = f * f * (3.0f - 2.0f * f);
    return hash1(i * 101 + k * 7919) * (1.0f - u) + hash1((i + 1) * 101 + k * 7919) * u;
}

static void fx_solid(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    (void)t; (void)sp;
    float b, s; palette_range(p, &b, &s);
    fill(o, b + s * 0.5f, 0.85f, v);
}

static void fx_breathe(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    float b, s; palette_range(p, &b, &s);
    float x = 0.5f - 0.5f * cosf(t * sp * 1.3f);
    fill(o, b + s * 0.5f, 0.85f, v * (0.08f + 0.92f * x * x));
}

static void fx_colorloop(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    float b, s; palette_range(p, &b, &s);
    fill(o, b + fmodf(t * sp * 30.0f, s), 0.9f, v);
}

static void fx_rainbow(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    float b, s; palette_range(p, &b, &s);
    for (int i = 0; i < LED_COUNT; i++) {
        hsv2rgb(b + i * s / LED_COUNT + t * sp * 25.0f, 0.95f, v, RGB(i));
    }
}

/* a bright head circling with a fading tail */
static void fx_comet(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    float b, s; palette_range(p, &b, &s);
    float head = fmodf(t * sp * 3.0f, (float)LED_COUNT);
    for (int i = 0; i < LED_COUNT; i++) {
        float behind = fmodf(head - i + LED_COUNT, (float)LED_COUNT);   /* 0 = head */
        float k = behind < 0.5f ? 1.0f - behind : powf(0.45f, behind);
        hsv2rgb(b + s * (0.5f - 0.08f * behind), 0.9f - 0.1f * k, v * k, RGB(i));
    }
}

/* two dots chasing each other, smoothly crossfading between pixels */
static void fx_chase(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    float b, s; palette_range(p, &b, &s);
    float pos = fmodf(t * sp * 2.0f, (float)LED_COUNT);
    for (int i = 0; i < LED_COUNT; i++) {
        float d1 = ring_d(i, pos), d2 = ring_d(i, pos + LED_COUNT / 2.0f);
        float k1 = fmaxf(0.0f, 1.0f - d1), k2 = fmaxf(0.0f, 1.0f - d2);
        hsv2rgb(b + s * (k1 >= k2 ? 0.3f : 0.7f), 0.9f, v * fmaxf(k1, k2), RGB(i));
    }
}

/* each pixel fades in and out on its own clock, random palette colours */
static void fx_twinkle(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    float b, s; palette_range(p, &b, &s);
    for (int i = 0; i < LED_COUNT; i++) {
        float rate = 0.35f + 0.5f * hash1(i * 53);
        float ph = t * sp * rate + hash1(i * 977);
        int cycle = (int)floorf(ph);
        float x = sinf((ph - cycle) * (float)M_PI);
        hsv2rgb(b + s * hash1(i * 31 + cycle * 17), 0.75f, v * x * x * x, RGB(i));
    }
}

/* a soft beam sweeping around, like a lighthouse seen from the side */
static void fx_lighthouse(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    float b, s; palette_range(p, &b, &s);
    float pos = fmodf(t * sp * 2.2f, (float)LED_COUNT);
    for (int i = 0; i < LED_COUNT; i++) {
        float k = expf(-ring_d(i, pos) * ring_d(i, pos) * 0.9f);
        hsv2rgb(b + s * 0.5f, 0.6f * (1.0f - k) + 0.3f, v * (0.05f + 0.95f * k), RGB(i));
    }
}

/* a pulse starting at a random pixel and running out both ways */
static void fx_ripple(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    float b, s; palette_range(p, &b, &s);
    float ph = t * sp * 0.7f;
    int n = (int)floorf(ph);
    float r = (ph - n) * 4.5f;                       /* radius 0..4.5 pixels */
    int origin = (int)(hash1(n * 13) * LED_COUNT);
    float hue = b + s * hash1(n * 29);
    for (int i = 0; i < LED_COUNT; i++) {
        float d = fabsf(ring_d(i, (float)origin) - r);
        float k = fmaxf(0.0f, 1.0f - d) * (1.0f - r / 4.5f);
        hsv2rgb(hue, 0.85f, v * k, RGB(i));
    }
}

/* rolling waves of colour across the ring */
static void fx_ocean(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    float b, s; palette_range(p, &b, &s);
    for (int i = 0; i < LED_COUNT; i++) {
        float w1 = sinf(i * 0.9f - t * sp * 1.6f), w2 = sinf(i * 1.7f + t * sp * 0.9f);
        float w = 0.5f + 0.25f * (w1 + w2);
        hsv2rgb(b + s * w, 0.85f, v * (0.35f + 0.65f * w), RGB(i));
    }
}

/* embers: warm flicker with heat drifting between neighbours */
static void fx_fire(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    (void)p;
    for (int i = 0; i < LED_COUNT; i++) {
        float heat = 0.55f * vnoise(t * sp * 6.0f, i) + 0.30f * vnoise(t * sp * 2.3f, i + 50) +
                     0.15f * vnoise(t * sp * 6.0f, (i + 1) % LED_COUNT);
        heat = fminf(1.0f, heat * 1.25f);
        /* deep red -> orange -> yellow-white as it gets hotter */
        hsv2rgb(4.0f + 42.0f * heat * heat, 1.0f - 0.35f * heat * heat * heat, v * (0.12f + 0.88f * heat), RGB(i));
    }
}

/* one calm flame: the whole ring flickers together, warm white */
static void fx_candle(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    (void)p;
    float f = 0.65f * vnoise(t * sp * 3.0f, 1) + 0.35f * vnoise(t * sp * 9.0f, 2);
    float k = 0.45f + 0.55f * f;
    for (int i = 0; i < LED_COUNT; i++) {
        float local = 0.9f + 0.1f * vnoise(t * sp * 5.0f, 10 + i);
        hsv2rgb(30.0f + 6.0f * f, 0.78f, v * k * local, RGB(i));
    }
}

/* slow curtains of green, teal and violet */
static void fx_aurora(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    (void)p;
    for (int i = 0; i < LED_COUNT; i++) {
        float a = 0.5f + 0.5f * sinf(i * 0.8f + t * sp * 0.55f);
        float c = 0.5f + 0.5f * sinf(i * 1.3f - t * sp * 0.33f + 1.7f);
        float hue = 130.0f + 150.0f * c * c;          /* green .. violet */
        hsv2rgb(hue, 0.85f, v * (0.15f + 0.85f * a * a), RGB(i));
    }
}

/* layered sines on angle and time, mapped through the palette */
static void fx_plasma(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    float b, s; palette_range(p, &b, &s);
    for (int i = 0; i < LED_COUNT; i++) {
        float a = (float)i / LED_COUNT * 2.0f * (float)M_PI;
        float x = sinf(a + t * sp) + sinf(2.0f * a - t * sp * 0.7f) + sinf(a * 0.5f + t * sp * 1.3f);
        float w = 0.5f + x / 6.0f;
        hsv2rgb(b + s * w, 0.9f, v * (0.4f + 0.6f * w), RGB(i));
    }
}

/* lub-dub, then rest */
static void fx_heartbeat(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    float b, s; palette_range(p, &b, &s);
    float ph = fmodf(t * sp * 0.9f, 1.0f);
    float k = expf(-powf((ph - 0.08f) * 22.0f, 2)) + 0.7f * expf(-powf((ph - 0.28f) * 22.0f, 2));
    fill(o, b + s * 0.02f, 0.95f, v * (0.06f + 0.94f * fminf(1.0f, k)));
}

/* attention: two quick flashes, then a short rest (alerts, focus timer) */
static void fx_flash(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    float b, s; palette_range(p, &b, &s);
    (void)sp;
    float ph = fmodf(t * 1.6f, 1.0f);
    bool on = ph < 0.12f || (ph > 0.24f && ph < 0.36f);
    fill(o, b + s * 0.5f, 0.9f, on ? v : v * 0.04f);
}

/* ---- groove: FreqMatrix and spectrum ---------------------------------------
 * No audio or tempo reaches the clock (reading the phone's sound needs
 * Android's record-audio permission, and no keyless tempo source works
 * everywhere). While music plays, these run a music-style pattern on their
 * own beat clock, tempo set by the speed slider (~70..150 BPM); nothing
 * playing: idle glow. */
static bool beat_now(float t, float sp, float *beats)
{
    app_state_t *st = app_state_lock();
    bool playing = st->media.playing;
    app_state_unlock();
    if (!playing) {
        return false;
    }
    float bpm = 60.0f + 45.0f * sp;                  /* sp 0.25..2 -> ~71..150 */
    *beats = t * bpm / 60.0f;
    return true;
}

/* sharp attack on the beat, decaying until the next */
static float beat_env(float beats)
{
    float f = beats - floorf(beats);
    return expf(-f * 4.5f);
}

/* spectrum: 7 bars bouncing on the beat; heights vary per beat, bass (pixel
 * 0) hits hardest on the downbeat */
static void fx_spectrum(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    float beats;
    if (!beat_now(t, sp, &beats)) {
        fx_breathe(p, t, sp * 0.4f, v * 0.3f, o);
        return;
    }
    float b, s; palette_range(p, &b, &s);
    bool rainbow = strcmp(p, "default") == 0;
    int n = (int)floorf(beats);
    float env = beat_env(beats);
    bool down = (n % 4) == 0;
    for (int i = 0; i < LED_COUNT; i++) {
        float h = 0.35f + 0.65f * hash1(n * 31 + i * 7);
        if (i == 0) h = down ? 1.0f : 0.8f;                /* kick */
        float l = fminf(1.0f, h * env + 0.06f);
        float hue = rainbow ? i * 42.0f : b + s * i / (LED_COUNT - 1);
        hsv2rgb(hue, 0.95f, v * l * l, RGB(i));
    }
}

/* FreqMatrix: each beat sends a pulse in from pixel 0 that flows around the
 * ring; the colour steps on every bar (4 beats) */
static void fx_freqmatrix(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    float beats;
    if (!beat_now(t, sp, &beats)) {
        fx_breathe(p, t, sp * 0.4f, v * 0.3f, o);
        return;
    }
    float b, s; palette_range(p, &b, &s);
    bool rainbow = strcmp(p, "default") == 0;
    for (int i = 0; i < LED_COUNT; i++) {
        /* pixel i shows the beat that left pixel 0 i/2 beats ago */
        float bt = beats - i * 0.5f;
        if (bt < 0) {
            o[i][0] = o[i][1] = o[i][2] = 0;
            continue;
        }
        int n = (int)floorf(bt), bar = n / 4;
        float hue = rainbow ? fmodf(bar * 137.5f, 360.0f) : b + s * hash1(bar * 13);
        float env = beat_env(bt);
        hsv2rgb(hue + (n % 4) * 8.0f, 0.95f, v * (0.05f + 0.95f * env * env), RGB(i));
    }
}

/* ---- song: follows the track's shape from its synced lyrics ----------------
 * The phone sends a song map (feeds/songmap.h): each part of the song gets a
 * colour (the chorus always the same one), the ring crossfades with a flash
 * when the song moves into a new part, and every lyric line sends a pulse
 * round the ring. Breaks go calm. No map (no synced lyrics): the groove. */
static bool media_pos(uint32_t *pos_ms)
{
    app_state_t *st = app_state_lock();
    media_info_t m = st->media;
    app_state_unlock();
    if (!m.playing) {
        return false;
    }
    int64_t pos = m.position_ms;
    if (m.pos_ts_us > 0) {
        pos += (int64_t)((esp_timer_get_time() - m.pos_ts_us) / 1000 * (m.rate > 0 ? m.rate : 1.0f));
    }
    *pos_ms = (uint32_t)(pos < 0 ? 0 : pos);
    return true;
}

/* a part's colour: chorus its own, verses spread round the wheel, breaks
 * a dim cool tone; with the custom palette, shades of the picked colour */
static void song_colour(const char *p, int key, float rgb[3])
{
    float hue, sat = 0.9f, val = 1.0f;
    if (strcmp(p, "album") == 0) {
        /* chorus: the cover's main colour; parts: its others; breaks: dim main */
        float h[3], s[3];
        int n = album_cols(h, s);
        int idx = key <= 1 ? 0 : (key - 1) % n;
        hue = h[idx] + (key > n ? 18.0f * (key / n) : 0.0f);
        sat = fmaxf(0.55f, s[idx]);
        val = key == 0 ? 0.35f : 1.0f;
    } else if (strcmp(p, "custom") == 0) {
        float h, s;
        custom_hs(&h, &s);
        hue = h + (key == 1 ? 0.0f : key == 0 ? -25.0f : (key % 2 ? 20.0f : -15.0f));
        sat = 0.9f;
        val = key == 0 ? 0.35f : key == 1 ? 1.0f : 0.75f;
    } else if (key == 0) {
        hue = 225.0f, val = 0.35f;
    } else if (key == 1) {
        hue = 330.0f;
    } else {
        hue = fmodf(40.0f + key * 137.5f, 360.0f);
    }
    hsv2rgb(hue, sat, val, &rgb[0], &rgb[1], &rgb[2]);
}

static void fx_song(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    uint32_t pos, since_sec, since_line, since_beat, beat_ms;
    int key, prev;
    if (!media_pos(&pos)) {
        fx_breathe(p, t, sp * 0.4f, v * 0.3f, o);
        return;
    }
    if (!feeds_song_sample(pos, &key, &prev, &since_sec, &since_line, &since_beat, &beat_ms)) {
        fx_freqmatrix(p, t, sp, v, o);            /* no synced lyrics: groove */
        return;
    }
    float a[3], b[3];
    song_colour(p, prev, a);
    song_colour(p, key, b);
    float mix = since_sec == UINT32_MAX ? 1.0f : fminf(1.0f, since_sec / 800.0f);
    float flash = since_sec == UINT32_MAX ? 0.0f : expf(-(float)since_sec / 250.0f) * 0.7f;
    for (int i = 0; i < LED_COUNT; i++) {
        /* the line pulse sweeps round: pixel i lights 45 ms after i-1 */
        /* real beat when the tempo is known (pulse decays within the beat),
         * else the lyric line (pulse sweeps round, pixel i 45 ms after i-1) */
        float env = 0.0f;
        if (since_beat != UINT32_MAX) {
            float f = (float)since_beat / beat_ms;
            float d = fabsf((float)i - (LED_COUNT - 1) / 2.0f) / LED_COUNT;   /* centre-out */
            env = f >= d * 0.3f ? expf(-(f - d * 0.3f) * 5.0f) : 0.0f;
        } else if (since_line != UINT32_MAX && since_line >= (uint32_t)(i * 45)) {
            env = expf(-(float)(since_line - i * 45) / 380.0f);
        }
        float lvl = key == 0 ? 0.25f + 0.15f * sinf(t * 1.5f + i) : 0.35f + 0.65f * env;
        for (int c = 0; c < 3; c++) {
            float col = a[c] * (1.0f - mix) + b[c] * mix;
            o[i][c] = v * fminf(1.0f, col * lvl + flash);
        }
    }
}

typedef struct {
    const char *name;
    effect_fn fn;
} effect_def_t;

static const effect_def_t s_effects[] = {
    E("colorloop",  fx_colorloop),
    E("rainbow",    fx_rainbow),
    E("solid",      fx_solid),
    E("breathe",    fx_breathe),
    E("comet",      fx_comet),
    E("chase",      fx_chase),
    E("twinkle",    fx_twinkle),
    E("lighthouse", fx_lighthouse),
    E("ripple",     fx_ripple),
    E("ocean",      fx_ocean),
    E("fire",       fx_fire),
    E("candle",     fx_candle),
    E("aurora",     fx_aurora),
    E("plasma",     fx_plasma),
    E("heartbeat",  fx_heartbeat),
    E("flash",      fx_flash),
    E("freqmatrix", fx_freqmatrix),
    E("spectrum",   fx_spectrum),
    E("song",       fx_song),
};

#define EFFECT_COUNT ((int)(sizeof(s_effects) / sizeof(s_effects[0])))

int led_effect_count(void)
{
    return EFFECT_COUNT;
}

const char *led_effect_name(int index)
{
    return index >= 0 && index < EFFECT_COUNT ? s_effects[index].name : "";
}

static int effect_index(const char *name)
{
    for (int i = 0; i < EFFECT_COUNT; i++) {
        if (strcmp(name, s_effects[i].name) == 0) {
            return i;
        }
    }
    return -1;
}

bool led_effect_valid(const char *name)
{
    return effect_index(name) >= 0;
}

bool led_effect_in_case(const char *name)
{
    return led_effect_valid(name);       /* all of ours read through the diffuser */
}

static void render_effect(const char *mode, const char *palette, float t, float speed,
                          float intensity, float px[LED_COUNT][3])
{
    int i = effect_index(mode);
    if (strcmp(palette, "custom") == 0) {
        float h, sat;
        custom_hs(&h, &sat);
        s_sat_scale = sat / 0.9f;          /* effects ask for ~0.9: land on the picked one */
    }
    (i >= 0 ? s_effects[i].fn : fx_colorloop)(palette, t, speed, intensity, px);
    s_sat_scale = 1.0f;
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
            hsv2rgb(*phase + i * 360.0f / n, 0.4f + 0.6f * ramp, fade, &r, &g, &b);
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
        hsv2rgb(5.0f + 35.0f * k, 1.0f - 0.75f * k * k, 0.15f + 0.85f * k, &r, &g, &b);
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
            hsv2rgb(h0 + 180.0f * mix, 0.85f, fade * (0.55f + 0.45f * sinf(a + *phase * 9.0f)), &rr, &gg, &bb);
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

/* Single output stage: current budget, then gamma, then RMT. Every effect,
 * overlay state and the boot animation goes through here. */
static void output(float px[LED_COUNT][3])
{
    float ma = 0;
    for (int i = 0; i < LED_COUNT; i++) {
        ma += (px[i][0] + px[i][1] + px[i][2]) * LED_MA_PER_CHANNEL;
    }
    float cap = (float)g_cfg.led_max_ma;
    float scale = ma > cap ? cap / ma : 1.0f;
    for (int i = 0; i < LED_COUNT; i++) {
        set_pixel(i, fminf(1.0f, px[i][0] * scale),
                     fminf(1.0f, px[i][1] * scale),
                     fminf(1.0f, px[i][2] * scale));
    }
    led_strip_refresh(s_strip);
}

/* ---- task ---------------------------------------------------------------- */

static void led_task(void *arg)
{
    (void)arg;
    float t = 0.0f;
    float boot_phase = 0.0f;
    const float dt = 0.02f;
    static float px[LED_COUNT][3];   /* static: no stack/heap churn per tick */

    for (;;) {
        app_state_t st;
        app_state_copy(&st);

        const char *mode = s_override[0] ? s_override : g_cfg.led_mode;
        const char *palette = g_cfg.led_palette;
        float intensity = g_cfg.led_intensity / 255.0f;
        float speed = 0.25f + (g_cfg.led_speed / 255.0f) * 1.75f;

        if (config_quiet_now()) {
            intensity *= 0.15f;
            if (strcmp(mode, "rainbow") == 0 || strcmp(mode, "colorloop") == 0) {
                mode = "solid";
                palette = "warm";
            }
        }

        if (s_boot_anim) {
            fx_boot(&boot_phase, dt, px);
        } else if (st.alert.active || st.quake.interrupt) {
            fill(px, 33, 1.0f, 0.35f + 0.65f * (0.5f + 0.5f * sinf(t * 3.5f)));
        } else if (st.mode == APP_PROVISION) {
            fill(px, 130, 0.9f, (fmodf(t, 1.0f) < 0.5f) ? 0.7f : 0.02f);
        } else if (st.net != NET_ONLINE) {
            fill(px, 215, 0.9f, 0.08f + 0.32f * (0.5f + 0.5f * sinf(t * 1.2f)));
        } else if (s_pixel_until_us > 0 && esp_timer_get_time() < s_pixel_until_us) {
            for (int i = 0; i < LED_COUNT; i++) {
                px[i][0] = s_pixel_rgb[i][0] / 255.0f;
                px[i][1] = s_pixel_rgb[i][1] / 255.0f;
                px[i][2] = s_pixel_rgb[i][2] / 255.0f;
            }
        } else {
            s_pixel_until_us = 0;
            if (st.media.playing) {
                intensity = fminf(1.0f, intensity * 1.15f);
            }
            render_effect(mode, palette, t, speed, intensity, px);
        }
        output(px);

        vTaskDelay(pdMS_TO_TICKS(20));
        t += dt;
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
