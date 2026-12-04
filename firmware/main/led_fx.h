#pragma once
/* The LED ring's effects as pure math: palettes, effects, gamma and the
 * current budget. No ESP-IDF: led.c gathers this frame's inputs (custom
 * colour, album colours, playback, song map sample) and sends the result to
 * the strip. Host-tested by firmware/test/led/. */
#include <stdbool.h>
#include <stdint.h>

#define LED_COUNT 7
#define LED_MA_PER_CHANNEL 20.0f   /* WS2812, worst case per colour channel */

/* Everything an effect may read besides time, speed and intensity. */
typedef struct {
    int custom_rgb;               /* 0xRRGGBB, the "custom" palette colour */
    int album_n;                  /* cover colours (art_palette), 0..3 */
    float album_h[3], album_s[3];
    bool playing;                 /* media playing */
    /* song map at the (offset) playback position (feeds_song_sample) */
    bool song_map;
    int song_key, song_prev;
    uint32_t since_sec, since_line;   /* UINT32_MAX = none */
    /* beat grid (map tempo or tap tempo): valid when beat_ms > 0 */
    uint32_t since_beat, beat_ms;
    int32_t beat_n;               /* index of the current beat (bar = beat_n / 4) */
} led_fx_in_t;

int led_fx_count(void);
const char *led_fx_name(int index);
int led_fx_index(const char *name);          /* -1 if unknown */
bool led_fx_uses_palette(const char *mode);  /* false: own colours (fire, candle, ...) */

/* What actually runs for the saved mode and palette: quiet hours hold
 * rainbow/colorloop still, a live colour-picker preview uses "custom". */
void led_fx_effective(const char *mode, const char *palette, bool quiet, bool preview,
                      const char **mode_out, const char **palette_out);

/* One frame of effect `mode` (unknown: colorloop) in `palette` into px
 * (0..1 linear, before gamma and the current budget). */
void led_fx_render(const led_fx_in_t *in, const char *mode, const char *palette,
                   float t, float speed, float intensity, float px[LED_COUNT][3]);

/* plain HSV (h degrees, s/v 0..1) for the boot and state animations */
void led_fx_hsv(float h, float s, float v, float *r, float *g, float *b);

void led_fx_gamma_init(void);
uint8_t led_fx_gamma(float v);               /* 0..1 -> PWM code after gamma */

/* Output stage: current budget, then gamma. out = the bytes for the strip;
 * returns the estimated draw in mA after the cap. */
float led_fx_output(const float px[LED_COUNT][3], int max_ma, uint8_t out[LED_COUNT][3]);
