#include "ui_internal.h"

#include <stdlib.h>
#include <string.h>
#include "feeds_store.h"
#include "lvgl_private.h"

/* Phone-drawn text lines (title, artist, lyric, next) for the music slide.
 * The phone renders them with its own fonts, so any script works (Japanese,
 * Cyrillic, accents, emoji). They arrive as run-length 4-bit alpha (RLE4,
 * feeds/textimg.h: 1-3 KB a line); LVGL's software renderer only draws 8-bit
 * alpha, so a small decoder expands them a few rows at a time, and the label colour comes
 * from the image recolor style. Buffers are owned here, on the LVGL task:
 * new ones are adopted from feeds_store, never freed mid-draw. */

#define STRIP 4

typedef struct {
    lv_image_dsc_t dsc;      /* virtual A8 image; matched by address */
    uint8_t *body;           /* u16 w, u16 h, then 4-bit rows */
    textimg_t img;
} text_slot_t;

#define LOGO_SLOT TEXT_SLOTS       /* the boot logo shares the decoder */
static text_slot_t s_slot[TEXT_SLOTS + 1];
static lv_image_decoder_t *s_dec;
static lv_draw_buf_t s_buf;
static uint8_t s_px[2048] __attribute__((aligned(4)));   /* 4 rows of 512, or 2 of a 1024 px title */
static const uint8_t k_dummy;    /* LVGL skips variable images with NULL data */

static text_slot_t *find(const void *src)
{
    for (int i = 0; i <= TEXT_SLOTS; i++) {
        if (src == &s_slot[i].dsc && s_slot[i].body) {
            return &s_slot[i];
        }
    }
    return NULL;
}

static lv_result_t mt_info(lv_image_decoder_t *d, lv_image_decoder_dsc_t *dsc, lv_image_header_t *h)
{
    (void)d;
    text_slot_t *t = find(dsc->src);
    if (!t) {
        return LV_RESULT_INVALID;
    }
    *h = t->dsc.header;
    return LV_RESULT_OK;
}

static lv_result_t mt_open(lv_image_decoder_t *d, lv_image_decoder_dsc_t *dsc)
{
    (void)d;
    text_slot_t *t = find(dsc->src);
    if (!t) {
        return LV_RESULT_INVALID;
    }
    dsc->header = t->dsc.header;
    dsc->decoded = NULL;
    dsc->user_data = t;
    return LV_RESULT_OK;
}

static lv_result_t mt_get_area(lv_image_decoder_t *d, lv_image_decoder_dsc_t *dsc,
                               const lv_area_t *full, lv_area_t *out)
{
    (void)d;
    text_slot_t *t = dsc->user_data;
    if (out->y1 == LV_COORD_MIN) {
        out->x1 = full->x1;
        out->x2 = full->x2;
        out->y1 = full->y1;
    } else {
        out->y1 = out->y2 + 1;
    }
    if (!t || out->y1 > full->y2) {
        return LV_RESULT_INVALID;
    }
    int span = out->x2 - out->x1 + 1;
    int strip = span > 0 ? (int)sizeof(s_px) / span : 0;
    if (strip > STRIP) {
        strip = STRIP;
    }
    out->y2 = LV_MIN(out->y1 + strip - 1, full->y2);
    if (strip < 1 || out->x1 < 0 || out->y1 < 0 || out->x2 >= t->img.w || out->y2 >= t->img.h) {
        return LV_RESULT_INVALID;           /* never read past the image or the buffer */
    }
    int w = out->x2 - out->x1 + 1, rows = out->y2 - out->y1 + 1;
    lv_draw_buf_init(&s_buf, w, rows, LV_COLOR_FORMAT_A8, w, s_px, sizeof(s_px));
    for (int r = 0; r < rows; r++) {
        textimg_row(&t->img, out->y1 + r, out->x1, w, s_px + r * w);
    }
    dsc->decoded = &s_buf;
    return LV_RESULT_OK;
}

static void mt_close(lv_image_decoder_t *d, lv_image_decoder_dsc_t *dsc)
{
    (void)d;
    dsc->decoded = NULL;
}

static void ensure_decoder(void)
{
    if (!s_dec) {
        s_dec = lv_image_decoder_create();
        lv_image_decoder_set_info_cb(s_dec, mt_info);
        lv_image_decoder_set_open_cb(s_dec, mt_open);
        lv_image_decoder_set_get_area_cb(s_dec, mt_get_area);
        lv_image_decoder_set_close_cb(s_dec, mt_close);
    }
}

static bool adopt(text_slot_t *t, uint8_t *body, size_t len)
{
    textimg_t img;
    if (!body || !textimg_check(body, len, &img)) {
        return false;
    }
    t->body = body;
    t->img = img;
    memset(&t->dsc, 0, sizeof(t->dsc));
    t->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    t->dsc.header.cf = LV_COLOR_FORMAT_A8;
    t->dsc.header.w = img.w;
    t->dsc.header.h = img.h;
    t->dsc.header.stride = img.w;
    t->dsc.data = &k_dummy;
    return true;
}

const void *media_text_logo_set(uint8_t *body, size_t len)
{
    ensure_decoder();
    media_text_logo_free();
    if (!adopt(&s_slot[LOGO_SLOT], body, len)) {
        free(body);
        return NULL;
    }
    return &s_slot[LOGO_SLOT].dsc;
}

void media_text_logo_free(void)
{
    free(s_slot[LOGO_SLOT].body);
    s_slot[LOGO_SLOT].body = NULL;
}

uint32_t media_text_sync(void)
{
    ensure_decoder();
    uint32_t changed = 0;
    for (int i = 0; i < TEXT_SLOTS; i++) {
        uint8_t *body;
        size_t len;
        if (!feeds_text_take(i, &body, &len)) {
            continue;
        }
        text_slot_t *t = &s_slot[i];
        free(t->body);
        t->body = NULL;
        if (!adopt(t, body, len)) {
            free(body);
        }
        changed |= 1u << i;
    }
    return changed;
}

const void *media_text_src(int slot)
{
    return slot >= 0 && slot < TEXT_SLOTS && s_slot[slot].body ? &s_slot[slot].dsc : NULL;
}

int media_text_h(int slot)
{
    return media_text_src(slot) ? s_slot[slot].img.h : 0;
}
