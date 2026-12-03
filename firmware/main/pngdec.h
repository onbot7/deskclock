#pragma once

/* Small PNG decoder for album art.
 *
 * Decodes straight to RGB565, box-averaging by a power of two until the
 * result fits max_dim x max_dim. Alpha is composited over black. Inflate is
 * the ESP32 mask ROM's miniz tinfl, so zlib costs no flash.
 *
 * Heap: the raw scanline buffer (h * (1 + row bytes), refused above max_raw)
 * plus an ~11 KB tinfl_decompressor. Nothing touches LVGL, so it is safe to
 * call from any task. Adam7 interlacing is supported only when no
 * downscaling is needed (Last.fm's 64s PNGs are not interlaced anyway).
 */

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

typedef enum {
    PNGDEC_OK = 0,
    PNGDEC_ERR_IO,          /* short read */
    PNGDEC_ERR_FORMAT,      /* not a PNG / corrupt structure / bad filter */
    PNGDEC_ERR_UNSUPPORTED, /* valid PNG this decoder does not handle */
    PNGDEC_ERR_TOO_BIG,     /* raw scanlines exceed max_raw */
    PNGDEC_ERR_NOMEM,
    PNGDEC_ERR_INFLATE,     /* zlib stream error or Adler-32 mismatch */
} pngdec_err_t;

typedef struct {
    uint32_t src_w, src_h;  /* from IHDR, valid once IHDR was parsed */
    uint8_t depth, ctype, interlace;
    size_t raw_size;        /* bytes of filtered scanlines */
    int out_w, out_h;       /* written to the output buffer */
    int shift;              /* downscale factor = 1 << shift */
} pngdec_info_t;

/* f must be positioned at the PNG signature. out must hold
 * max_dim * max_dim pixels; the image is written with stride out_w. */
pngdec_err_t pngdec_decode(FILE *f, uint16_t *out, int max_dim, size_t max_raw,
                           pngdec_info_t *info);

const char *pngdec_strerror(pngdec_err_t err);
