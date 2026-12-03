#pragma once
#include <stdint.h>

/* Proportional 4-bit bitmap font, ASCII 32..126 (tools/gen_updater_font.py) */
typedef struct {
    uint8_t w, adv;
    int8_t xoff;
    uint32_t off;           /* into bits: rows of (w + 1) / 2 bytes, h rows */
} ufont_glyph_t;

typedef struct {
    uint8_t h;
    const ufont_glyph_t *g;
    const uint8_t *bits;
} ufont_t;

extern const ufont_t ufont_body, ufont_title;
