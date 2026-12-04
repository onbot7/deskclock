/* Host tests for main/led_fx.c: every effect x palette at a few times.
 * run.sh builds it with ASan/UBSan; -v prints the 7 pixels (RGB bytes
 * after gamma, as the strip would get them). */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "led_fx.h"

static const char *const k_pal[] = { "default", "warm", "cool", "forest", "custom", "album" };
#define NPAL 6
static const float k_t[] = { 0.0f, 1.3f, 5.7f, 37.25f };
#define NT 4

/* effects that are deliberately fixed-colour (their own hues) */
static bool own_colours(const char *m)
{
    return !strcmp(m, "fire") || !strcmp(m, "candle") || !strcmp(m, "aurora") ||
           !strcmp(m, "sunrise") || !strcmp(m, "embers");
}

static int g_verbose;
static int g_fail;

#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: " __VA_ARGS__); printf("\n"); g_fail++; } } while (0)

static led_fx_in_t base_in(void)
{
    led_fx_in_t in;
    memset(&in, 0, sizeof(in));
    in.custom_rgb = 0xAF52DE;            /* purple: away from the other ranges */
    in.album_n = 2;
    in.album_h[0] = 300.0f, in.album_s[0] = 0.8f;     /* magenta + pink cover */
    in.album_h[1] = 335.0f, in.album_s[1] = 0.6f;
    in.playing = true;
    in.song_map = true;
    in.song_key = 1, in.song_prev = 2;
    in.since_sec = 5000, in.since_line = 300;
    in.beat_ms = 500;
    return in;
}

/* the song inputs led.c would derive at playback time t (s): 120 BPM grid,
 * a lyric line every 2.3 s, a new section every 9 s */
static void song_at(led_fx_in_t *in, float t)
{
    uint32_t ms = (uint32_t)(t * 1000.0f + 0.5f);
    in->beat_n = (int32_t)(ms / 500);
    in->since_beat = ms % 500;
    in->since_line = ms % 2300;
    in->since_sec = ms % 9000;
    in->song_key = 1 + (int)(ms / 9000) % 3;
    in->song_prev = 1 + (int)(ms / 9000 + 2) % 3;
}

static void frame(const led_fx_in_t *in0, const char *mode, const char *pal, float t, uint8_t out[LED_COUNT][3])
{
    led_fx_in_t one = *in0, *in = &one;
    if (in->beat_ms) {
        song_at(in, t);
    }
    float px[LED_COUNT][3];
    for (int i = 0; i < LED_COUNT; i++) {
        px[i][0] = px[i][1] = px[i][2] = -99.0f;        /* must all be written */
    }
    led_fx_render(in, mode, pal, t, 1.128f, 0.5f, px);
    for (int i = 0; i < LED_COUNT; i++) {
        for (int c = 0; c < 3; c++) {
            CHECK(px[i][c] >= 0.0f && px[i][c] <= 1.0f && !isnan(px[i][c]),
                  "%s/%s t=%.2f px[%d][%d]=%f out of 0..1", mode, pal, t, i, c, px[i][c]);
        }
    }
    led_fx_output(px, 420, out);
}

static void print_frame(const char *mode, const char *pal, float t, uint8_t o[LED_COUNT][3])
{
    printf("%-11s %-7s t=%5.2f ", mode, pal, t);
    for (int i = 0; i < LED_COUNT; i++) {
        printf(" %3d,%3d,%3d", o[i][0], o[i][1], o[i][2]);
    }
    printf("\n");
}

static bool same(uint8_t a[LED_COUNT][3], uint8_t b[LED_COUNT][3])
{
    return memcmp(a, b, LED_COUNT * 3) == 0;
}

static int diff(uint8_t a[LED_COUNT][3], uint8_t b[LED_COUNT][3])
{
    int d = 0;
    for (int i = 0; i < LED_COUNT; i++) {
        for (int c = 0; c < 3; c++) {
            d += abs((int)a[i][c] - (int)b[i][c]);
        }
    }
    return d;
}

static void test_effects(void)
{
    led_fx_in_t in = base_in();
    static uint8_t img[64][NPAL][NT][LED_COUNT][3];
    int n = led_fx_count();
    assert(n <= 64);
    for (int e = 0; e < n; e++) {
        const char *m = led_fx_name(e);
        assert(led_fx_index(m) == e);
        for (int p = 0; p < NPAL; p++) {
            for (int k = 0; k < NT; k++) {
                frame(&in, m, k_pal[p], k_t[k], img[e][p][k]);
                if (g_verbose) {
                    print_frame(m, k_pal[p], k_t[k], img[e][p][k]);
                }
            }
        }
    }
    for (int e = 0; e < n; e++) {
        const char *m = led_fx_name(e);
        /* 1. palettes: every pair of palettes looks different (summed over the times) */
        if (!own_colours(m)) {
            for (int a = 0; a < NPAL; a++) {
                for (int b = a + 1; b < NPAL; b++) {
                    int d = 0;
                    for (int k = 0; k < NT; k++) {
                        d += diff(img[e][a][k], img[e][b][k]);
                    }
                    CHECK(d > 40 * NT, "%s: palette %s and %s look the same (diff %d)", m, k_pal[a], k_pal[b], d);
                }
            }
        }
        /* 2. animation: something changes over time (solid is static by design) */
        if (strcmp(m, "solid") != 0) {
            for (int p = 0; p < NPAL; p++) {
                bool moved = false;
                for (int k = 1; k < NT; k++) {
                    moved |= !same(img[e][p][0], img[e][p][k]);
                }
                CHECK(moved, "%s/%s: frozen over time", m, k_pal[p]);
            }
        }
    }
}

/* the custom colour must only change the "custom" palette */
static void test_custom_isolated(void)
{
    led_fx_in_t a = base_in(), b = base_in();
    a.custom_rgb = 0xFF2D55;
    b.custom_rgb = 0xE0E0FF;           /* pale: low saturation */
    for (int e = 0; e < led_fx_count(); e++) {
        const char *m = led_fx_name(e);
        for (int p = 0; p < NPAL; p++) {
            for (int k = 0; k < NT; k++) {
                uint8_t x[LED_COUNT][3], y[LED_COUNT][3];
                frame(&a, m, k_pal[p], k_t[k], x);
                frame(&b, m, k_pal[p], k_t[k], y);
                if (strcmp(k_pal[p], "custom") != 0) {
                    CHECK(same(x, y), "%s/%s t=%.2f: changed by the custom colour", m, k_pal[p], k_t[k]);
                }
            }
        }
    }
    /* and it lands on the picked colour: solid red custom = red ring */
    uint8_t o[LED_COUNT][3];
    a.custom_rgb = 0xFF0000;
    frame(&a, "solid", "custom", 0, o);
    CHECK(o[0][0] > 100 && o[0][1] < 10 && o[0][2] < 10, "solid custom red = %d,%d,%d", o[0][0], o[0][1], o[0][2]);
    a.custom_rgb = 0x00FF00;
    frame(&a, "solid", "custom", 0, o);
    CHECK(o[0][1] > 100 && o[0][0] < 10 && o[0][2] < 10, "solid custom green = %d,%d,%d", o[0][0], o[0][1], o[0][2]);
}

/* the album palette follows the cover and falls back to accent blue */
static void test_album(void)
{
    led_fx_in_t a = base_in(), b = base_in();
    b.album_h[0] = 280.0f, b.album_h[1] = 300.0f;
    uint8_t x[LED_COUNT][3], y[LED_COUNT][3];
    frame(&a, "solid", "album", 0, x);
    frame(&b, "solid", "album", 0, y);
    CHECK(!same(x, y), "album palette ignores the cover colours");
    b.album_n = 0;
    frame(&b, "solid", "album", 0, y);
    CHECK(y[0][2] > y[0][0], "album without art should be blue-ish: %d,%d,%d", y[0][0], y[0][1], y[0][2]);
}

static void test_output(void)
{
    float px[LED_COUNT][3];
    uint8_t out[LED_COUNT][3];
    for (int i = 0; i < LED_COUNT; i++) {
        px[i][0] = px[i][1] = px[i][2] = 1.0f;
    }
    float ma = led_fx_output(px, 420, out);
    CHECK(ma > 415 && ma <= 420.5f && out[0][0] == 255, "full white at 420 mA cap: %.1f mA, %d", ma, out[0][0]);
    ma = led_fx_output(px, 250, out);
    CHECK(ma <= 251 && ma > 230, "full white capped at 250: %.1f mA", ma);
    ma = led_fx_output(px, 20, out);
    CHECK(ma <= 21, "cap 20: %.1f mA", ma);
    px[0][0] = -0.5f;                  /* never wraps to a bright byte */
    led_fx_output(px, 420, out);
    CHECK(out[0][0] == 0, "negative input -> %d", out[0][0]);
    for (int v = 1; v < 256; v++) {
        CHECK(led_fx_gamma(v / 255.0f) >= led_fx_gamma((v - 1) / 255.0f), "gamma not monotonic at %d", v);
    }
    CHECK(led_fx_gamma(1.0f) == 255 && led_fx_gamma(0.0f) == 0, "gamma ends");
}

/* fire, candle and co. keep their own colours even on the custom palette
 * (the custom colour's saturation used to wash them out) */
static void test_own_colours(void)
{
    led_fx_in_t a = base_in();
    a.custom_rgb = 0xE0E0FF;           /* pale pick: saturation 0.12 */
    for (int e = 0; e < led_fx_count(); e++) {
        const char *m = led_fx_name(e);
        if (led_fx_uses_palette(m)) {
            continue;
        }
        CHECK(own_colours(m), "%s: own colours but not listed in the test", m);
        for (int k = 0; k < NT; k++) {
            uint8_t x[LED_COUNT][3], y[LED_COUNT][3];
            frame(&a, m, "custom", k_t[k], x);
            frame(&a, m, "default", k_t[k], y);
            CHECK(same(x, y), "%s t=%.2f: custom palette changed an own-colour effect", m, k_t[k]);
        }
    }
}

static void test_effective(void)
{
    const char *m, *p;
    led_fx_effective("rainbow", "cool", false, false, &m, &p);
    CHECK(!strcmp(m, "rainbow") && !strcmp(p, "cool"), "plain: %s/%s", m, p);
    led_fx_effective("rainbow", "cool", true, false, &m, &p);
    CHECK(!strcmp(m, "solid") && !strcmp(p, "cool"), "quiet keeps the palette: %s/%s", m, p);
    led_fx_effective("colorloop", "default", true, false, &m, &p);
    CHECK(!strcmp(m, "solid") && !strcmp(p, "warm"), "quiet full wheel -> warm: %s/%s", m, p);
    led_fx_effective("ocean", "forest", true, false, &m, &p);
    CHECK(!strcmp(m, "ocean") && !strcmp(p, "forest"), "quiet other effects untouched: %s/%s", m, p);
    led_fx_effective("ocean", "forest", false, true, &m, &p);
    CHECK(!strcmp(m, "ocean") && !strcmp(p, "custom"), "preview -> custom: %s/%s", m, p);
}

static float level(const float px[LED_COUNT][3], int i)
{
    return px[i][0] + px[i][1] + px[i][2];
}

/* song: the beat lands on the beat (every pixel peaks at since_beat 0, all
 * together) and is clearly visible; the downbeat hits hardest */
static void test_song_beat(void)
{
    led_fx_in_t in = base_in();
    in.since_sec = 20000;               /* well inside a section: no crossfade/flash */
    in.song_key = in.song_prev = 2;
    in.beat_ms = 500;
    const uint32_t at[] = { 0, 20, 60, 120, 250, 499 };
    float lv[6][LED_COUNT];
    for (int k = 0; k < 6; k++) {
        float px[LED_COUNT][3];
        in.since_beat = at[k];
        in.beat_n = 5;
        led_fx_render(&in, "song", "default", 1.0f, 1.128f, 0.5f, px);
        for (int i = 0; i < LED_COUNT; i++) {
            lv[k][i] = level(px, i);
        }
    }
    for (int i = 0; i < LED_COUNT; i++) {
        for (int k = 1; k < 6; k++) {
            CHECK(lv[k][i] <= lv[k - 1][i] + 1e-6f, "song px %d: brighter at %u ms than at %u ms after the beat",
                  i, at[k], at[k - 1]);
        }
        CHECK(fabsf(lv[0][i] - lv[0][0]) < 1e-4f, "song: px %d does not peak with px 0 on the beat", i);
        CHECK(lv[0][i] > 2.5f * lv[5][i], "song px %d: pulse too faint (%.3f vs %.3f)", i, lv[0][i], lv[5][i]);
    }
    float px[LED_COUNT][3];
    in.since_beat = 0;
    in.beat_n = 8;                      /* a bar's first beat */
    led_fx_render(&in, "song", "default", 1.0f, 1.128f, 0.5f, px);
    CHECK(level(px, 0) > lv[0][0], "song: downbeat not stronger");
    in.beat_n = -3;                     /* before the grid's phase: still fine */
    led_fx_render(&in, "song", "default", 1.0f, 1.128f, 0.5f, px);
    /* tap tempo without a song map: pulses on the beat in one colour */
    in.song_map = false;
    in.beat_n = 5;
    led_fx_render(&in, "song", "warm", 1.0f, 1.128f, 0.5f, px);
    float on = level(px, 3);
    in.since_beat = 300;
    led_fx_render(&in, "song", "warm", 1.0f, 1.128f, 0.5f, px);
    CHECK(on > 2.5f * level(px, 3), "song tap tempo without map: no beat (%.3f vs %.3f)", on, level(px, 3));
    /* spectrum / freqmatrix follow the grid when one is known */
    in.song_map = true;
    const char *groove[] = { "spectrum", "freqmatrix" };
    for (int g = 0; g < 2; g++) {
        in.since_beat = 0;
        led_fx_render(&in, groove[g], "default", 1.0f, 1.128f, 0.5f, px);
        float a = level(px, 0);
        in.since_beat = 400;
        led_fx_render(&in, groove[g], "default", 1.0f, 1.128f, 0.5f, px);
        CHECK(a > 2.0f * level(px, 0), "%s ignores the beat grid (%.3f vs %.3f)", groove[g], a, level(px, 0));
    }
}

int main(int argc, char **argv)
{
    g_verbose = argc > 1 && !strcmp(argv[1], "-v");
    led_fx_gamma_init();
    test_output();
    test_effects();
    test_custom_isolated();
    test_album();
    test_own_colours();
    test_effective();
    test_song_beat();
    if (g_fail) {
        printf("test_led_fx: %d FAILED\n", g_fail);
        return 1;
    }
    printf("test_led_fx: OK (%d effects x %d palettes)\n", led_fx_count(), NPAL);
    return 0;
}
