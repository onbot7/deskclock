#include "ui_internal.h"

#include <string.h>
#include "config.h"
#include "lvgl_private.h"
#include "wallpaper.h"

/* Shared slide background: the active wallpaper, darkened so white text reads
 * on any picture. A virtual 240x320 image whose decoder reads the wallpaper
 * straight from its flash mapping and scales each pixel's channels in
 * strips (2x2 box blur, 25 % brightness), so it costs no RAM beyond one
 * strip and LVGL only copies pixels
 * (no opacity layer over the whole screen). Every slide except the clock
 * (shows the wallpaper itself) and music (album blur) sits on it. */

#define BD_STRIP 4              /* rows per decode call; static buffer = 240*4*2 B */

static lv_image_dsc_t s_dsc;
static lv_image_decoder_t *s_dec;
static lv_draw_buf_t s_buf;
static uint16_t s_px[SCREEN_W * BD_STRIP] __attribute__((aligned(4)));
static const uint16_t *s_src;   /* wallpaper pixels in flash, refreshed per open */

static lv_result_t bd_info(lv_image_decoder_t *d, lv_image_decoder_dsc_t *dsc, lv_image_header_t *h)
{
    (void)d;
    if (dsc->src != &s_dsc) {
        return LV_RESULT_INVALID;
    }
    *h = s_dsc.header;
    return LV_RESULT_OK;
}

static lv_result_t bd_open(lv_image_decoder_t *d, lv_image_decoder_dsc_t *dsc)
{
    (void)d;
    if (dsc->src != &s_dsc) {
        return LV_RESULT_INVALID;
    }
    const lv_image_dsc_t *w = wallpaper_present(g_cfg.wallpaper_index) && !wallpaper_uploading()
                                  ? wallpaper_image(g_cfg.wallpaper_index) : NULL;
    s_src = w && w->data && w->header.w == SCREEN_W && w->header.h == SCREEN_H
                ? (const uint16_t *)w->data : NULL;
    dsc->header = s_dsc.header;
    dsc->decoded = NULL;
    return LV_RESULT_OK;
}

static inline uint32_t spread(uint16_t c)
{
    return (c | ((uint32_t)c << 16)) & 0x07E0F81Fu;
}

static lv_result_t bd_get_area(lv_image_decoder_t *d, lv_image_decoder_dsc_t *dsc,
                               const lv_area_t *full, lv_area_t *out)
{
    (void)d;
    if (out->y1 == LV_COORD_MIN) {
        out->x1 = full->x1;
        out->x2 = full->x2;
        out->y1 = full->y1;
    } else {
        out->y1 = out->y2 + 1;
    }
    if (out->y1 > full->y2) {
        return LV_RESULT_INVALID;
    }
    out->y2 = LV_MIN(out->y1 + BD_STRIP - 1, full->y2);
    int w = out->x2 - out->x1 + 1, rows = out->y2 - out->y1 + 1;
    lv_draw_buf_init(&s_buf, w, rows, LV_COLOR_FORMAT_RGB565, w * 2, s_px, sizeof(s_px));
    for (int r = 0; r < rows; r++) {
        uint16_t *o = s_px + r * w;
        if (!s_src) {
            memset(o, 0, (size_t)w * 2);
            continue;
        }
        /* 2x2 box blur, then 25 % brightness. Each pixel is spread into
         * 0x07E0F81F lanes (G high, R and B low, with spare bits between)
         * so four can be summed in one 32-bit add per pixel and divided
         * once: sum / 4 (blur) / 4 (dim) = >> 4. */
        int y = out->y1 + r;
        const uint16_t *ra = s_src + y * SCREEN_W;
        const uint16_t *rb = s_src + (y + 1 < SCREEN_H ? y + 1 : y) * SCREEN_W;
        /* column sums are shared by neighbouring outputs: compute each once */
        int xa = out->x1;
        uint32_t col = spread(ra[xa]) + spread(rb[xa]);
        for (int x = 0; x < w; x++, xa++) {
            int xb = xa + 1 < SCREEN_W ? xa + 1 : xa;
            uint32_t next = spread(ra[xb]) + spread(rb[xb]);
            uint32_t v = ((col + next) >> 4) & 0x07E0F81Fu;
            o[x] = (uint16_t)(v | (v >> 16));
            col = next;
        }
    }
    dsc->decoded = &s_buf;
    return LV_RESULT_OK;
}

static void bd_close(lv_image_decoder_t *d, lv_image_decoder_dsc_t *dsc)
{
    (void)d;
    dsc->decoded = NULL;
}

bool backdrop_available(void)
{
    return wallpaper_present(g_cfg.wallpaper_index) && !wallpaper_uploading();
}

lv_obj_t *backdrop_attach(lv_obj_t *slide)
{
    if (!s_dec) {
        s_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
        s_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
        s_dsc.header.w = SCREEN_W;
        s_dsc.header.h = SCREEN_H;
        s_dsc.header.stride = SCREEN_W * 2;
        /* LVGL skips decoders for a variable image whose data is NULL
         * (image_decoder_get_info), so point it at something; bd_open
         * matches the descriptor by address and never reads this. */
        static const uint8_t k_dummy;
        s_dsc.data = &k_dummy;
        s_dec = lv_image_decoder_create();
        lv_image_decoder_set_info_cb(s_dec, bd_info);
        lv_image_decoder_set_open_cb(s_dec, bd_open);
        lv_image_decoder_set_get_area_cb(s_dec, bd_get_area);
        lv_image_decoder_set_close_cb(s_dec, bd_close);
    }
    lv_obj_t *img = lv_image_create(slide);
    lv_obj_set_pos(img, 0, 0);
    lv_obj_set_size(img, SCREEN_W, SCREEN_H);
    lv_image_set_src(img, &s_dsc);
    lv_obj_move_to_index(img, 0);           /* under everything the screen draws */
    if (!backdrop_available()) {
        lv_obj_add_flag(img, LV_OBJ_FLAG_HIDDEN);
    }
    return img;
}

void backdrop_refresh(lv_obj_t *img)
{
    if (!img) {
        return;
    }
    if (backdrop_available()) {
        lv_obj_clear_flag(img, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(img, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_invalidate(img);
}
