/* Host regression test and benchmark for main/picture.c (see run.sh). */
#define _POSIX_C_SOURCE 199309L
#include "picture.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int s_fail;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); \
    printf(__VA_ARGS__); printf("\n"); if (++s_fail > 20) exit(1); } } while (0)

static uint16_t all[65536], buf[65536];

static uint32_t s_rng = 12345;
static uint32_t rnd(void) { s_rng = s_rng * 1664525u + 1013904223u; return s_rng >> 8; }
static int rnd_in(int lo, int hi) { return lo + (int)(rnd() % (uint32_t)(hi - lo + 1)); }

static bool is_grey(uint16_t c)
{
    int r5 = c >> 11, g6 = (c >> 5) & 63, b5 = c & 31;
    return r5 == b5 && (g6 >> 1) == r5;
}

static uint16_t apply1(uint16_t c)
{
    picture_apply(&c, 1, 1);
    return c;
}

static void test_defaults_identity(void)
{
    picture_params_t p;
    picture_defaults(&p);
    for (int force = 0; force < 2; force++) {
        picture_test_force = force;
        picture_set(&p);
        CHECK(force || picture_is_identity(), "defaults not flagged identity");
        /* all 65536 colours, as 256 strips of 256x1 */
        memcpy(buf, all, sizeof(buf));
        for (int i = 0; i < 256; i++) picture_apply(buf + i * 256, 256, 1);
        for (int i = 0; i < 65536; i++) CHECK(buf[i] == all[i], "force=%d px %04x -> %04x", force, i, buf[i]);
    }
    picture_test_force = false;
    printf("ok  defaults are identity for all 65536 colours (fast path and forced LUT path)\n");
}

static void test_greys(void)
{
    picture_params_t p;
    int n = 0;
    for (int trial = 0; trial < 3000; trial++) {
        picture_defaults(&p);
        p.exposure = rnd_in(-100, 100);
        p.contrast = rnd_in(-100, 100);
        p.gamma = rnd_in(50, 200);
        p.highlights = rnd_in(-100, 100);
        p.shadows = rnd_in(-100, 100);
        p.vibrance = rnd_in(-100, 100);
        p.sat = rnd_in(0, 200);
        if (trial % 3 == 0) { p.exposure = p.contrast = p.highlights = p.shadows = 0; p.gamma = 100; }
        picture_test_force = trial & 1;
        picture_set(&p);
        for (int r5 = 0; r5 < 32; r5++) {
            for (int lo = 0; lo < 2; lo++) {
                uint16_t c = (uint16_t)((r5 << 11) | ((2 * r5 + lo) << 5) | r5);
                uint16_t o = apply1(c);
                CHECK(is_grey(o), "grey %04x -> %04x (exp %d con %d gam %d hl %d sh %d vib %d sat %d)",
                      c, o, p.exposure, p.contrast, p.gamma, p.highlights, p.shadows, p.vibrance, p.sat);
                n++;
            }
        }
    }
    picture_test_force = false;
    printf("ok  %d greys stay grey (warmth 0 / tint 0, random exposure/contrast/gamma/hl/sh/sat/vibrance)\n", n);
}

static void channels(uint16_t c, int *r, int *g, int *b) { *r = c >> 11; *g = (c >> 5) & 63; *b = c & 31; }

static void test_monotonic(void)
{
    picture_params_t p;
    /* (a) brighter exposure never darkens any channel of any colour */
    static uint16_t prev[65536];
    picture_defaults(&p);
    for (int e = -100; e <= 100; e += 5) {
        p.exposure = e;
        picture_set(&p);
        memcpy(buf, all, sizeof(buf));
        for (int i = 0; i < 256; i++) picture_apply(buf + i * 256, 256, 1);
        if (e > -100) {
            for (int i = 0; i < 65536; i++) {
                int r0, g0, b0, r1, g1, b1;
                channels(prev[i], &r0, &g0, &b0);
                channels(buf[i], &r1, &g1, &b1);
                CHECK(r1 >= r0 && g1 >= g0 && b1 >= b0, "exposure %d: %04x %04x -> %04x", e, i, prev[i], buf[i]);
            }
        }
        memcpy(prev, buf, sizeof(buf));
    }
    /* (b) every tone curve is monotonic in its input, for random settings */
    for (int trial = 0; trial < 2000; trial++) {
        picture_defaults(&p);
        p.exposure = rnd_in(-100, 100); p.contrast = rnd_in(-100, 100); p.gamma = rnd_in(50, 200);
        p.highlights = rnd_in(-100, 100); p.shadows = rnd_in(-100, 100);
        p.warmth = rnd_in(-100, 100); p.tint = rnd_in(-100, 100);
        picture_set(&p);
        int lr = -1, lg = -1, lb = -1;
        for (int i = 0; i < 64; i++) {
            int r, g, b;
            channels(apply1((uint16_t)(((i >> 1) << 11) | (i << 5) | (i >> 1))), &r, &g, &b);
            CHECK(r >= lr && g >= lg && b >= lb, "tone curve not monotonic at %d (trial %d)", i, trial);
            lr = r; lg = g; lb = b;
        }
    }
    printf("ok  exposure monotonic (-100..100 over all colours); tone curves monotonic (2000 random settings)\n");
}

static void fill_photo(uint16_t *px, int n)
{
    for (int i = 0; i < n; i++) {
        int x = i % 240, y = i / 240;
        int r = (x * 31 / 239 + rnd_in(-2, 2)) & 31, g = (y * 63 / 319 + rnd_in(-3, 3)) & 63, b = ((x + y) * 31 / 558) & 31;
        px[i] = (uint16_t)((r << 11) | (g << 5) | b);
    }
}

static void test_sharpen(void)
{
    picture_params_t p;
    picture_defaults(&p);
    /* sharpen 0 with forced colour/tone stages = identity on random images */
    picture_test_force = true;
    picture_set(&p);
    for (int t = 0; t < 50; t++) {
        int w = rnd_in(1, 240), h = rnd_in(1, 24);
        for (int i = 0; i < w * h; i++) buf[i] = all[i] = (uint16_t)rnd();
        picture_apply(buf, w, h);
        for (int i = 0; i < w * h; i++) CHECK(buf[i] == all[i], "sharpen 0 changed px %d", i);
    }
    picture_test_force = false;
    /* flat images are left alone at full strength */
    p.sharpen = 100;
    picture_set(&p);
    for (int i = 0; i < 240 * 24; i++) buf[i] = 0x7BEF;
    picture_apply(buf, 240, 24);
    for (int i = 0; i < 240 * 24; i++) CHECK(buf[i] == 0x7BEF, "flat changed");
    /* a vertical grey edge gets more contrast and stays grey */
    for (int y = 0; y < 24; y++) for (int x = 0; x < 240; x++) buf[y * 240 + x] = x < 120 ? 0x4208 : 0xA514;
    picture_apply(buf, 240, 24);
    CHECK(buf[5 * 240 + 119] < 0x4208 && buf[5 * 240 + 120] > 0xA514, "edge not sharpened: %04x %04x",
          buf[5 * 240 + 119], buf[5 * 240 + 120]);
    CHECK(buf[5 * 240 + 10] == 0x4208, "far from edge changed");
    printf("ok  sharpen 0 = identity (random strips), flat areas untouched, edges steepened\n");
    for (int i = 0; i < 65536; i++) all[i] = (uint16_t)i;
}

static double bench(const picture_params_t *p, bool photo)
{
    static uint16_t frame[240 * 320], work[240 * 320];
    if (photo) fill_photo(frame, 240 * 320);
    else for (int i = 0; i < 240 * 320; i++) frame[i] = (i / 240 / 40) % 2 ? 0x18E3 : ((i % 240) < 100 ? 0xFFFF : 0x2124);
    picture_set(p);
    int reps = 200;
    struct timespec a, b;
    double best = 1e9;
    for (int r = 0; r < reps; r++) {
        memcpy(work, frame, sizeof(work));
        clock_gettime(CLOCK_MONOTONIC, &a);
        for (int y = 0; y < 320; y += 24) {          /* strips of 240x24, the last one 240x8 */
            int h = 320 - y < 24 ? 320 - y : 24;
            picture_apply(work + y * 240, 240, h);
        }
        clock_gettime(CLOCK_MONOTONIC, &b);
        double ms = (b.tv_sec - a.tv_sec) * 1e3 + (b.tv_nsec - a.tv_nsec) / 1e6;
        if (ms < best) best = ms;
    }
    return best;
}

int main(int argc, char **argv)
{
    for (int i = 0; i < 65536; i++) all[i] = (uint16_t)i;
    test_defaults_identity();
    test_greys();
    test_monotonic();
    test_sharpen();
    if (s_fail) {
        printf("%d FAILURES\n", s_fail);
        return 1;
    }
    if (argc > 1 && strcmp(argv[1], "bench") == 0) {
        picture_params_t d, tone, col, all_on;
        picture_defaults(&d);
        tone = d; tone.exposure = 20; tone.contrast = 30; tone.warmth = 25;
        col = tone; col.vibrance = 40; col.sat = 120;
        all_on = col; all_on.sharpen = 60;
        printf("bench, best of 200, full 240x320 frame as 240x24 strips (host CPU, -O2):\n");
        const char *names[] = { "defaults", "tone LUTs", "tone+sat+vibrance", "all + sharpen 60" };
        picture_params_t *ps[] = { &d, &tone, &col, &all_on };
        for (int i = 0; i < 4; i++) {
            printf("  %-20s photo-like %.3f ms   flat UI %.3f ms\n", names[i], bench(ps[i], true), bench(ps[i], false));
        }
    }
    printf("PASS\n");
    return 0;
}
