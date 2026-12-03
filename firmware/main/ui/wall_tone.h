#pragma once
/* Wallpaper analysis for the lock screen: a Material-You-style accent and
 * the mean brightness behind each text block, so text can adapt. */
#include <stdbool.h>
#include <stdint.h>

enum { WT_STATUS, WT_TIME, WT_DATE, WT_ICONS, WT_REGIONS };

typedef struct {
    bool     valid;
    bool     accent_ok;            /* false for grey / monochrome images */
    uint32_t accent;               /* 0xRRGGBB */
    uint8_t  luma[WT_REGIONS];     /* 0..255 mean luminance per region */
} wall_tone_t;

/* px: 240x320 RGB565 (LVGL native order), e.g. the mmapped wallpaper. */
void wall_tone_analyze(const uint16_t *px, int w, int h, wall_tone_t *out);
