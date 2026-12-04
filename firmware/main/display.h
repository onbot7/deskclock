#pragma once

void display_init(void);

/* Live ILI9341 analogue tuning (values validated by config.c):
 *   vrh   0xC0 GVDD level, 3..63      (higher = more drive)
 *   vcomh 0xC5 VCOMH, 0..100          vcoml 0xC5 VCOML, 0..100
 *   voff  0xC7 VCOM offset, 0..127 (64 = none; lower = negative offset)
 * Sent under the LVGL lock so it never interleaves with a flush. */
void display_apply_tuning(int vrh, int vcomh, int vcoml, int voff);

/* Panel scan rate (ILI9341 FRMCTR1 0xB1), 70..119 Hz, live. */
void display_set_refresh(int hz);

/* Rebuild the software picture pipeline (picture.c) from g_cfg.lcd_exposure,
 * lcd_contrast, lcd_gamma, lcd_highlights, lcd_shadows, lcd_warmth, lcd_tint,
 * lcd_vibrance, lcd_sat and lcd_sharpen, and redraw the screen. Live. */
void display_set_picture(void);

#include <stdint.h>
typedef struct {
    uint32_t frames;        /* frames rendered since boot */
    uint64_t render_us;     /* total render + flush time */
    uint64_t wait_us;       /* part of render_us spent waiting for SPI DMA */
    uint32_t render_max_us; /* slowest frame since the previous call */
} display_gfx_t;
void display_gfx_stats(display_gfx_t *out);
