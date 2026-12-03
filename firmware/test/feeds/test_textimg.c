/* Host tests for main/feeds/textimg.c */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "textimg.h"

/* Shared vector, also in the Android Rle4Test: 5x2, row 0 = 0,0,15,7,0, row 1 blank. */
static const uint8_t k_vec[] = {
    0x05, 0x80, 0x02, 0x00,             /* w = 5 | RLE flag, h = 2 */
    0x00, 0x00, 0x04, 0x00, 0x05, 0x00, /* row offsets 0, 4, end 5 */
    0x01, 0x81, 0xF7, 0x00,             /* 2 blank, 2 literal (15,7), 1 blank */
    0x04,                               /* 5 blank */
};

static void test_raw(void)
{
    uint8_t b[4 + 108 * 28];
    memset(b, 0, sizeof b);
    b[0] = 216; b[1] = 0; b[2] = 28; b[3] = 0;          /* 216 x 28 */
    textimg_t t;
    assert(textimg_check(b, sizeof b, &t) && t.w == 216 && t.h == 28 && !t.rle);
    assert(!textimg_check(b, sizeof b - 1, &t));         /* short */
    assert(!textimg_check(b, 3, &t));
    b[0] = 217;                                         /* one line wider than the box: */
    assert(!textimg_check(b, sizeof b, &t));            /* still sized for 216, so rejected */
    b[0] = 7; b[2] = 2;                                 /* odd width: stride rounds up */
    b[4] = 0xF1; b[7] = 0x20;
    assert(textimg_check(b, 4 + 4 * 2, &t));
    uint8_t px[7];
    textimg_row(&t, 0, 0, 7, px);
    assert(px[0] == 255 && px[1] == 17 && px[2] == 0 && px[6] == 34);
    textimg_row(&t, 0, 1, 2, px);                       /* partial span */
    assert(px[0] == 17 && px[1] == 0);
    static uint8_t big[4 + 108 * 113];
    big[0] = 216; big[2] = 112;                         /* four lyric lines fit */
    assert(textimg_check(big, 4 + 108 * 112, &t) && t.h == 112);
    big[2] = 113;                                       /* taller than four lines */
    assert(!textimg_check(big, 4 + 108 * 113, &t));
    b[2] = 0;
    assert(!textimg_check(b, 4, &t));
}

/* Title/artist lines may be wider than their box (the clock scrolls them):
 * up to TEXT_LINE_MAX_W for a single line, never for multi-line lyrics. */
static void test_wide_line(void)
{
    static uint8_t b[4 + 2 * 29 + 28 * 16];   /* up to 9 run tokens per row */
    textimg_t t;
    for (int w = 600; w <= TEXT_LINE_MAX_W + 1; w += TEXT_LINE_MAX_W + 1 - 600) {
        memset(b, 0, sizeof b);
        b[0] = (uint8_t)(w & 0xFF);
        b[1] = (uint8_t)(((w >> 8) & 0x7F) | 0x80);    /* RLE */
        b[2] = 28;
        /* each row: blank runs of 128 covering w px */
        uint8_t *d = b + 4 + 2 * 29;
        int off = 0;
        for (int y = 0; y < 28; y++) {
            b[4 + 2 * y] = (uint8_t)off;
            b[4 + 2 * y + 1] = (uint8_t)(off >> 8);
            int left = w;
            while (left > 0) {
                int n = left > 128 ? 128 : left;
                d[off++] = (uint8_t)(n - 1);
                left -= n;
            }
        }
        b[4 + 2 * 28] = (uint8_t)off;
        b[4 + 2 * 28 + 1] = (uint8_t)(off >> 8);
        bool ok = textimg_check(b, 4 + 2 * 29 + (size_t)off, &t);
        assert(ok == (w <= TEXT_LINE_MAX_W));
    }
}

static void test_rle(void)
{
    textimg_t t;
    assert(textimg_check(k_vec, sizeof k_vec, &t) && t.rle && t.w == 5 && t.h == 2);
    uint8_t px[5];
    textimg_row(&t, 0, 0, 5, px);
    assert(px[0] == 0 && px[1] == 0 && px[2] == 255 && px[3] == 7 * 17 && px[4] == 0);
    textimg_row(&t, 0, 3, 2, px);                       /* span starting mid literal */
    assert(px[0] == 7 * 17 && px[1] == 0);
    textimg_row(&t, 1, 0, 5, px);
    for (int i = 0; i < 5; i++) {
        assert(px[i] == 0);
    }

    uint8_t b[sizeof k_vec];
    memcpy(b, k_vec, sizeof b);
    assert(!textimg_check(b, sizeof b - 1, &t));        /* last row cut */
    b[14] = 0x05;                                       /* row 1 covers 6 px, not 5 */
    assert(!textimg_check(b, sizeof b, &t));
    memcpy(b, k_vec, sizeof b);
    b[13] = 0x80;                                       /* trailing literal with no data byte */
    assert(!textimg_check(b, sizeof b, &t));
    memcpy(b, k_vec, sizeof b);
    b[6] = 0x09;                                        /* row offset past the data */
    assert(!textimg_check(b, sizeof b, &t));
    memcpy(b, k_vec, sizeof b);
    b[6] = 0x03;                                        /* offsets must cover each row exactly */
    assert(!textimg_check(b, sizeof b, &t));
    assert(!textimg_check(k_vec, 9, &t));               /* offset table cut */
}

int main(void)
{
    test_raw();
    test_rle();
    test_wide_line();
    assert(textimg_slot("title") == TEXT_TITLE && textimg_slot("artist") == TEXT_ARTIST);
    assert(textimg_slot("lyric") == TEXT_LYRIC && textimg_slot("next") == TEXT_NEXT);
    assert(textimg_slot("x") == -1 && textimg_slot(NULL) == -1);
    puts("test_textimg: OK");
    return 0;
}
