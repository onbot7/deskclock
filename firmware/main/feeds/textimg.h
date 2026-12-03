#pragma once
/* Text drawn on the phone (any script: Japanese, Cyrillic, ...) and shown
 * by the music slide (and the boot logo) as a 4-bit alpha image tinted by
 * the label colour. Body of POST /media/text?slot=... and /boot/logo:
 *
 *   raw:  u16 w, u16 h (little-endian), then rows of 4-bit alpha, two pixels
 *         per byte (high nibble first), each row padded to a whole byte.
 *   RLE4: u16 (w | 0x8000), u16 h, u16 rowoff[h + 1] (byte offsets of each
 *         row into the data, rowoff[h] = data length), then per row tokens:
 *         t < 0x80   -> t + 1 transparent pixels
 *         t >= 0x80  -> (t & 0x7F) + 1 literal pixels, 4-bit, 2 per byte
 *         Each row covers exactly w pixels. Text is mostly transparent, so
 *         a line costs 1-3 KB instead of up to 12 KB raw.
 * Host-tested by test_textimg.c; the phone side is Rle4.kt. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TEXT_MAX_W 216
#define TEXT_MAX_H 112          /* four lines of a lyric */
/* A single line (title, artist) may be wider than its box: the music slide
 * scrolls it (marquee) instead of cutting it with "...". */
#define TEXT_LINE_MAX_W 1024
#define TEXT_LINE_MAX_H 32
#define TEXT_RLE_FLAG 0x8000

enum { TEXT_TITLE = 0, TEXT_ARTIST, TEXT_LYRIC, TEXT_NEXT, TEXT_SLOTS };

typedef struct {
    uint16_t w, h, stride;      /* stride: raw only */
    bool rle;
    const uint8_t *rowoff;      /* RLE: h + 1 little-endian u16 */
    const uint8_t *data;        /* points into the checked body */
} textimg_t;

bool textimg_check(const uint8_t *body, size_t len, textimg_t *out);
/* Pixels x0 .. x0+n-1 of row y as 8-bit alpha (0..255). Caller keeps the
 * span inside the image. */
void textimg_row(const textimg_t *t, int y, int x0, int n, uint8_t *out);
int  textimg_slot(const char *name);     /* TEXT_* or -1 */
