#pragma once
/* Lightroom-style picture pipeline for the whole screen, applied in the
 * display flush to native (not yet byte-swapped) RGB565 strips.
 *
 * Plain C with no ESP-IDF dependency so firmware/test/picture/ can build it
 * on the host. Order per pixel: white balance -> exposure -> shadows /
 * highlights -> gamma -> contrast (all folded into per-channel LUTs), then
 * saturation / vibrance, then an unsharp mask on luma over the strip. */

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    int exposure;   /* -100..100, 0     (+-1.5 stops) */
    int contrast;   /* -100..100, 0     S-curve around mid grey */
    int gamma;      /* 50..200,   100   (= 1.00; >100 lifts midtones) */
    int highlights; /* -100..100, 0 */
    int shadows;    /* -100..100, 0 */
    int warmth;     /* -100..100, 0     blue <-> amber */
    int tint;       /* -100..100, 0     green <-> magenta */
    int vibrance;   /* -100..100, 0     saturation that spares saturated colours */
    int sat;        /* 0..200,    100 */
    int sharpen;    /* 0..100,    0     unsharp mask */
} picture_params_t;

#define PICTURE_MAX_W 320   /* widest strip the sharpen row buffers take */

void picture_defaults(picture_params_t *p);

/* Builds the tables for p into the idle half of a double buffer and publishes
 * it with one atomic pointer store. Out-of-range values are clamped. Callers
 * must not run two picture_set() at once (display.c holds the LVGL lock). */
void picture_set(const picture_params_t *p);

/* True when every setting is at its default (picture_apply is a no-op). */
bool picture_is_identity(void);

/* In place on w x h native RGB565 pixels, row stride w. */
void picture_apply(uint16_t *px, int w, int h);

#ifdef PICTURE_TEST
/* Host test hook: build every stage even when its settings are default. */
extern bool picture_test_force;
#endif
