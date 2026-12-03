#include "pngdec.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include "miniz.h"   /* ESP-IDF: esp_rom/include/miniz.h, tinfl lives in mask ROM */

#define PNG_MAX_SIDE 4096u
#define MAX_SHIFT    3          /* 8x8 boxes: 64 * 255 still fits a uint16_t */

#define CHUNK_IHDR 0x49484452u
#define CHUNK_PLTE 0x504C5445u
#define CHUNK_IDAT 0x49444154u
#define CHUNK_IEND 0x49454E44u
#define CHUNK_TRNS 0x74524E53u

typedef struct {
    tinfl_decompressor inf;     /* ~11 KB, which is why this lives on the heap */
    uint8_t pal[256][4];        /* RGBA, unset entries are opaque black */
    uint8_t in[512];
    uint8_t ctype;
    uint8_t depth;
} ctx_t;

static const uint8_t A7_X0[7] = {0, 4, 0, 2, 0, 1, 0};
static const uint8_t A7_Y0[7] = {0, 0, 4, 0, 2, 0, 1};
static const uint8_t A7_DX[7] = {8, 8, 4, 4, 2, 2, 1};
static const uint8_t A7_DY[7] = {8, 8, 8, 4, 4, 2, 2};

static uint32_t be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

static unsigned channels(uint8_t ctype)
{
    switch (ctype) {
    case 0: return 1;   /* grey */
    case 2: return 3;   /* RGB */
    case 3: return 1;   /* palette index */
    case 4: return 2;   /* grey + alpha */
    case 6: return 4;   /* RGBA */
    default: return 0;
    }
}

static bool depth_ok(uint8_t ctype, uint8_t depth)
{
    switch (ctype) {
    case 0: return depth == 1 || depth == 2 || depth == 4 || depth == 8 || depth == 16;
    case 3: return depth == 1 || depth == 2 || depth == 4 || depth == 8;
    case 2:
    case 4:
    case 6: return depth == 8 || depth == 16;
    default: return false;
    }
}

static size_t row_bytes(uint32_t w, unsigned bits_pp)
{
    return ((size_t)w * bits_pp + 7) / 8;
}

static void pass_dims(uint32_t w, uint32_t h, int p, uint32_t *pw, uint32_t *ph)
{
    *pw = w > A7_X0[p] ? (w - A7_X0[p] + A7_DX[p] - 1) / A7_DX[p] : 0;
    *ph = h > A7_Y0[p] ? (h - A7_Y0[p] + A7_DY[p] - 1) / A7_DY[p] : 0;
}

static size_t raw_size(uint32_t w, uint32_t h, unsigned bits_pp, bool adam7)
{
    if (!adam7) {
        return (size_t)h * (1 + row_bytes(w, bits_pp));
    }
    size_t total = 0;
    for (int p = 0; p < 7; p++) {
        uint32_t pw, ph;
        pass_dims(w, h, p, &pw, &ph);
        if (pw && ph) {
            total += (size_t)ph * (1 + row_bytes(pw, bits_pp));
        }
    }
    return total;
}

/* Undo one scanline's filter in place; prev is the previous unfiltered
 * scanline of the same (sub)image, or NULL for the first. */
static bool unfilter(uint8_t *row, const uint8_t *prev, size_t n, size_t bpp, uint8_t type)
{
    size_t i;
    switch (type) {
    case 0:
        return true;
    case 1:
        for (i = bpp; i < n; i++) {
            row[i] = (uint8_t)(row[i] + row[i - bpp]);
        }
        return true;
    case 2:
        if (prev) {
            for (i = 0; i < n; i++) {
                row[i] = (uint8_t)(row[i] + prev[i]);
            }
        }
        return true;
    case 3:
        for (i = 0; i < n; i++) {
            unsigned a = i >= bpp ? row[i - bpp] : 0;
            unsigned b = prev ? prev[i] : 0;
            row[i] = (uint8_t)(row[i] + ((a + b) >> 1));
        }
        return true;
    case 4:
        for (i = 0; i < n; i++) {
            int a = i >= bpp ? row[i - bpp] : 0;
            int b = prev ? prev[i] : 0;
            int c = (prev && i >= bpp) ? prev[i - bpp] : 0;
            int p = a + b - c;
            int pa = abs(p - a), pb = abs(p - b), pc = abs(p - c);
            row[i] = (uint8_t)(row[i] + ((pa <= pb && pa <= pc) ? a : (pb <= pc ? b : c)));
        }
        return true;
    default:
        return false;
    }
}

/* Pixel x of an unfiltered scanline as 8-bit RGB, alpha composited on black. */
static void get_px(const ctx_t *c, const uint8_t *row, uint32_t x, unsigned rgb[3])
{
    unsigned r, g, b, a = 255;
    bool wide = c->depth == 16;   /* 16-bit samples: keep the high byte */

    switch (c->ctype) {
    case 0:
    case 3: {
        unsigned v;
        if (c->depth >= 8) {
            v = row[x * (c->depth / 8)];
        } else {
            unsigned bit = x * c->depth;
            v = (row[bit >> 3] >> (8 - c->depth - (bit & 7))) & ((1u << c->depth) - 1);
        }
        if (c->ctype == 3) {
            r = c->pal[v][0];
            g = c->pal[v][1];
            b = c->pal[v][2];
            a = c->pal[v][3];
        } else {
            if (c->depth < 8) {
                v = v * 255 / ((1u << c->depth) - 1);
            }
            r = g = b = v;
        }
        break;
    }
    case 2:
        r = row[x * (wide ? 6 : 3)];
        g = row[x * (wide ? 6 : 3) + (wide ? 2 : 1)];
        b = row[x * (wide ? 6 : 3) + (wide ? 4 : 2)];
        break;
    case 4:
        r = g = b = row[x * (wide ? 4 : 2)];
        a = row[x * (wide ? 4 : 2) + (wide ? 2 : 1)];
        break;
    default: /* 6 */
        r = row[x * (wide ? 8 : 4)];
        g = row[x * (wide ? 8 : 4) + (wide ? 2 : 1)];
        b = row[x * (wide ? 8 : 4) + (wide ? 4 : 2)];
        a = row[x * (wide ? 8 : 4) + (wide ? 6 : 3)];
        break;
    }
    if (a != 255) {
        r = (r * a + 127) / 255;
        g = (g * a + 127) / 255;
        b = (b * a + 127) / 255;
    }
    rgb[0] = r;
    rgb[1] = g;
    rgb[2] = b;
}

static inline uint16_t rgb565(unsigned r, unsigned g, unsigned b)
{
    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

static pngdec_err_t emit(const ctx_t *c, uint8_t *raw, uint16_t *out, pngdec_info_t *info)
{
    const uint32_t w = info->src_w, h = info->src_h;
    const unsigned bits = channels(c->ctype) * c->depth;
    const size_t fbpp = (bits + 7) / 8;
    unsigned px[3];

    if (info->interlace) {
        /* Adam7, only reached with shift == 0: scatter each pass in place. */
        uint8_t *p = raw;
        for (int pass = 0; pass < 7; pass++) {
            uint32_t pw, ph;
            pass_dims(w, h, pass, &pw, &ph);
            if (!pw || !ph) {
                continue;
            }
            size_t prb = row_bytes(pw, bits);
            const uint8_t *prev = NULL;
            for (uint32_t r = 0; r < ph; r++, p += prb + 1) {
                if (!unfilter(p + 1, prev, prb, fbpp, p[0])) {
                    return PNGDEC_ERR_FORMAT;
                }
                uint32_t y = A7_Y0[pass] + r * A7_DY[pass];
                for (uint32_t i = 0; i < pw; i++) {
                    get_px(c, p + 1, i, px);
                    out[y * w + A7_X0[pass] + i * A7_DX[pass]] = rgb565(px[0], px[1], px[2]);
                }
                prev = p + 1;
            }
        }
        return PNGDEC_OK;
    }

    const int s = info->shift;
    const uint32_t ow = (uint32_t)info->out_w, oh = (uint32_t)info->out_h;
    const uint32_t mask = (1u << s) - 1;
    const size_t rb = row_bytes(w, bits);
    uint16_t *acc = NULL;
    if (s) {
        acc = calloc(ow * 3, sizeof(uint16_t));
        if (!acc) {
            return PNGDEC_ERR_NOMEM;
        }
    }

    const uint8_t *prev = NULL;
    for (uint32_t y = 0; y < (oh << s); y++) {
        uint8_t *line = raw + (size_t)y * (rb + 1);
        if (!unfilter(line + 1, prev, rb, fbpp, line[0])) {
            free(acc);
            return PNGDEC_ERR_FORMAT;
        }
        prev = line + 1;
        if (!s) {
            for (uint32_t x = 0; x < w; x++) {
                get_px(c, line + 1, x, px);
                out[y * ow + x] = rgb565(px[0], px[1], px[2]);
            }
            continue;
        }
        for (uint32_t x = 0; x < (ow << s); x++) {
            get_px(c, line + 1, x, px);
            uint16_t *a = &acc[(x >> s) * 3];
            a[0] += px[0];
            a[1] += px[1];
            a[2] += px[2];
        }
        if ((y & mask) == mask) {
            const unsigned n = 1u << (2 * s);
            uint16_t *dst = &out[(y >> s) * ow];
            for (uint32_t x = 0; x < ow; x++) {
                dst[x] = rgb565(acc[x * 3] / n, acc[x * 3 + 1] / n, acc[x * 3 + 2] / n);
            }
            memset(acc, 0, ow * 3 * sizeof(uint16_t));
        }
    }
    free(acc);
    return PNGDEC_OK;
}

pngdec_err_t pngdec_decode(FILE *f, uint16_t *out, int max_dim, size_t max_raw,
                           pngdec_info_t *info)
{
    static const uint8_t SIG[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    pngdec_info_t local;
    if (!info) {
        info = &local;
    }
    memset(info, 0, sizeof(*info));
    if (!f || !out || max_dim < 1) {
        return PNGDEC_ERR_UNSUPPORTED;
    }

    uint8_t hdr[13];
    if (fread(hdr, 1, 8, f) != 8) {
        return PNGDEC_ERR_IO;
    }
    if (memcmp(hdr, SIG, 8) != 0) {
        return PNGDEC_ERR_FORMAT;
    }

    /* The ~12 KB tinfl context lives only for this decode. It used to be
     * static, which cost 12 KB of RAM forever for an occasional 64 px
     * Last.fm cover; if the heap can't spare it now the cover simply comes
     * on the next try. */
    ctx_t *c = calloc(1, sizeof(*c));
    if (!c) {
        return PNGDEC_ERR_NOMEM;
    }
    for (int i = 0; i < 256; i++) {
        c->pal[i][3] = 255;
    }

    uint8_t *raw = NULL;
    size_t raw_len = 0, raw_pos = 0;
    bool have_ihdr = false, z_done = false;
    pngdec_err_t err = PNGDEC_OK;

    for (;;) {
        uint8_t ch[8];
        if (fread(ch, 1, 8, f) != 8) {
            /* Tolerate a missing IEND once every pixel byte has arrived. */
            if (!(have_ihdr && raw_pos == raw_len)) {
                err = PNGDEC_ERR_IO;
            }
            break;
        }
        const uint32_t len = be32(ch);
        const uint32_t type = be32(ch + 4);
        if (len > 0x7FFFFFFFu || (!have_ihdr && type != CHUNK_IHDR)) {
            err = PNGDEC_ERR_FORMAT;
            break;
        }

        if (type == CHUNK_IHDR) {
            if (have_ihdr || len != 13) {
                err = PNGDEC_ERR_FORMAT;
                break;
            }
            if (fread(hdr, 1, 13, f) != 13) {
                err = PNGDEC_ERR_IO;
                break;
            }
            const uint32_t w = be32(hdr), h = be32(hdr + 4);
            info->src_w = w;
            info->src_h = h;
            info->depth = c->depth = hdr[8];
            info->ctype = c->ctype = hdr[9];
            info->interlace = hdr[12];
            if (w == 0 || h == 0 || hdr[10] != 0 || hdr[11] != 0 || hdr[12] > 1) {
                err = PNGDEC_ERR_FORMAT;
                break;
            }
            if (!depth_ok(c->ctype, c->depth)) {
                err = PNGDEC_ERR_UNSUPPORTED;
                break;
            }
            if (w > PNG_MAX_SIDE || h > PNG_MAX_SIDE) {
                err = PNGDEC_ERR_TOO_BIG;
                break;
            }
            int shift = 0;
            while (shift < MAX_SHIFT &&
                   ((w >> shift) > (uint32_t)max_dim || (h >> shift) > (uint32_t)max_dim)) {
                shift++;
            }
            info->shift = shift;
            info->out_w = (int)(w >> shift);
            info->out_h = (int)(h >> shift);
            if (info->out_w > max_dim || info->out_h > max_dim) {
                err = PNGDEC_ERR_TOO_BIG;
                break;
            }
            if (info->out_w == 0 || info->out_h == 0 || (info->interlace && shift)) {
                err = PNGDEC_ERR_UNSUPPORTED;
                break;
            }
            raw_len = raw_size(w, h, channels(c->ctype) * c->depth, info->interlace);
            info->raw_size = raw_len;
            if (raw_len > max_raw) {
                err = PNGDEC_ERR_TOO_BIG;
                break;
            }
            raw = malloc(raw_len);
            if (!raw) {
                err = PNGDEC_ERR_NOMEM;
                break;
            }
            tinfl_init(&c->inf);
            have_ihdr = true;
        } else if (type == CHUNK_PLTE) {
            if (len % 3 || len > 768) {
                err = PNGDEC_ERR_FORMAT;
                break;
            }
            for (uint32_t i = 0; i < len / 3; i++) {
                if (fread(c->pal[i], 1, 3, f) != 3) {
                    err = PNGDEC_ERR_IO;
                    break;
                }
            }
        } else if (type == CHUNK_TRNS && c->ctype == 3 && len <= 256) {
            for (uint32_t i = 0; i < len; i++) {
                if (fread(&c->pal[i][3], 1, 1, f) != 1) {
                    err = PNGDEC_ERR_IO;
                    break;
                }
            }
        } else if (type == CHUNK_IDAT) {
            uint32_t left = len;
            while (left && err == PNGDEC_OK) {
                size_t n = left < sizeof(c->in) ? left : sizeof(c->in);
                if (fread(c->in, 1, n, f) != n) {
                    err = PNGDEC_ERR_IO;
                    break;
                }
                left -= (uint32_t)n;
                size_t off = 0;
                while (!z_done && off < n) {
                    size_t in_n = n - off;
                    size_t out_n = raw_len - raw_pos;
                    tinfl_status st = tinfl_decompress(&c->inf, c->in + off, &in_n,
                                                       raw, raw + raw_pos, &out_n,
                                                       TINFL_FLAG_PARSE_ZLIB_HEADER |
                                                       TINFL_FLAG_HAS_MORE_INPUT |
                                                       TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
                    off += in_n;
                    raw_pos += out_n;
                    if (st == TINFL_STATUS_DONE) {
                        z_done = true;
                    } else if (st < 0) {
                        err = PNGDEC_ERR_INFLATE;
                        break;
                    } else if (st == TINFL_STATUS_HAS_MORE_OUTPUT) {
                        err = PNGDEC_ERR_FORMAT;   /* more pixels than IHDR allows */
                        break;
                    } else if (in_n == 0 && out_n == 0) {
                        err = PNGDEC_ERR_INFLATE;  /* no progress */
                        break;
                    }
                }
            }
        } else if (type == CHUNK_IEND) {
            break;
        } else if (fseek(f, (long)len, SEEK_CUR) != 0) {
            err = PNGDEC_ERR_IO;
        }
        if (err != PNGDEC_OK) {
            break;
        }
        if (fseek(f, 4, SEEK_CUR) != 0) {   /* CRC; Adler-32 guards the pixels */
            err = PNGDEC_ERR_IO;
            break;
        }
    }

    if (err == PNGDEC_OK && (!have_ihdr || raw_pos != raw_len)) {
        err = z_done ? PNGDEC_ERR_FORMAT : PNGDEC_ERR_IO;
    }
    if (err == PNGDEC_OK) {
        err = emit(c, raw, out, info);
    }
    free(raw);
    free(c);
    if (err != PNGDEC_OK) {
        info->out_w = info->out_h = 0;
    }
    return err;
}

const char *pngdec_strerror(pngdec_err_t err)
{
    switch (err) {
    case PNGDEC_OK: return "ok";
    case PNGDEC_ERR_IO: return "truncated";
    case PNGDEC_ERR_FORMAT: return "corrupt";
    case PNGDEC_ERR_UNSUPPORTED: return "unsupported";
    case PNGDEC_ERR_TOO_BIG: return "too big";
    case PNGDEC_ERR_NOMEM: return "out of memory";
    case PNGDEC_ERR_INFLATE: return "inflate failed";
    default: return "?";
    }
}
