#include "textimg.h"

#include <string.h>

static uint16_t u16(const uint8_t *p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

/* Walk one RLE row; true if it covers exactly w pixels in exactly len bytes. */
static bool rle_row_ok(const uint8_t *p, size_t len, int w)
{
    size_t i = 0;
    int x = 0;
    while (i < len) {
        uint8_t t = p[i++];
        int n = (t & 0x7F) + 1;
        if (t & 0x80) {
            size_t bytes = (size_t)(n + 1) / 2;
            if (bytes > len - i) {
                return false;
            }
            i += bytes;
        }
        x += n;
        if (x > w) {
            return false;
        }
    }
    return x == w;
}

bool textimg_check(const uint8_t *body, size_t len, textimg_t *out)
{
    if (!body || len < 4) {
        return false;
    }
    uint16_t wf = u16(body);
    bool rle = (wf & TEXT_RLE_FLAG) != 0;
    uint16_t w = (uint16_t)(wf & ~TEXT_RLE_FLAG);
    uint16_t h = u16(body + 2);
    int max_w = h <= TEXT_LINE_MAX_H ? TEXT_LINE_MAX_W : TEXT_MAX_W;
    if (w < 1 || w > max_w || h < 1 || h > TEXT_MAX_H) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->w = w;
    out->h = h;
    out->rle = rle;
    if (!rle) {
        uint16_t stride = (uint16_t)((w + 1) / 2);
        if (len != 4 + (size_t)stride * h) {
            return false;
        }
        out->stride = stride;
        out->data = body + 4;
        return true;
    }
    size_t table = 2 * ((size_t)h + 1);
    if (len < 4 + table) {
        return false;
    }
    const uint8_t *off = body + 4;
    const uint8_t *data = off + table;
    size_t dlen = len - 4 - table;
    if (u16(off) != 0 || u16(off + 2 * h) != dlen) {
        return false;
    }
    for (int y = 0; y < h; y++) {
        uint16_t a = u16(off + 2 * y), b = u16(off + 2 * (y + 1));
        if (b < a || b > dlen || !rle_row_ok(data + a, b - a, w)) {
            return false;
        }
    }
    out->rowoff = off;
    out->data = data;
    return true;
}

void textimg_row(const textimg_t *t, int y, int x0, int n, uint8_t *out)
{
    if (!t->rle) {
        const uint8_t *in = t->data + (size_t)y * t->stride;
        for (int i = 0; i < n; i++) {
            int sx = x0 + i;
            uint8_t b = in[sx >> 1];
            out[i] = (uint8_t)(((sx & 1) ? (b & 0x0F) : (b >> 4)) * 17);
        }
        return;
    }
    const uint8_t *p = t->data + u16(t->rowoff + 2 * y);
    int x = 0, end = x0 + n;
    while (x < end) {
        uint8_t tok = *p++;
        int run = (tok & 0x7F) + 1;
        if (!(tok & 0x80)) {
            for (int k = 0; k < run; k++, x++) {
                if (x >= x0 && x < end) {
                    out[x - x0] = 0;
                }
            }
            continue;
        }
        for (int k = 0; k < run; k++, x++) {
            if (x >= x0 && x < end) {
                uint8_t b = p[k >> 1];
                out[x - x0] = (uint8_t)(((k & 1) ? (b & 0x0F) : (b >> 4)) * 17);
            }
        }
        p += (run + 1) / 2;
    }
}

int textimg_slot(const char *name)
{
    static const char *const names[TEXT_SLOTS] = { "title", "artist", "lyric", "next" };
    for (int i = 0; name && i < TEXT_SLOTS; i++) {
        if (strcmp(name, names[i]) == 0) {
            return i;
        }
    }
    return -1;
}
