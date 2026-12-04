#include "picture.h"

#include <math.h>
#include <stdatomic.h>
#include <string.h>

/* Everything one frame needs, rebuilt as a whole on every settings change
 * (float allowed there) and published by an atomic pointer swap, so a flush
 * never sees half of one setting and half of another. */
typedef struct {
    uint8_t lr[32], lb[32], lg[64];  /* tone curves, 5/6-bit in -> 5/6-bit out */
    int16_t k_sat;                   /* saturation gain, 256 = 1.0 */
    int16_t vib;                     /* vibrance, -256..256 */
    int16_t sharp;                   /* unsharp gain on the Laplacian, >> 10 */
    bool tone, color, any;
} pic_tab_t;

static pic_tab_t s_tab[2];
static pic_tab_t *_Atomic s_cur;     /* NULL = nothing built yet = identity */

/* Luma rows for the unsharp mask: previous, current and next row. */
static uint8_t s_y[3][PICTURE_MAX_W];

#ifdef PICTURE_TEST
bool picture_test_force;
#define FORCE picture_test_force
#else
#define FORCE false
#endif

void picture_defaults(picture_params_t *p)
{
    memset(p, 0, sizeof(*p));
    p->gamma = 100;
    p->sat = 100;
}

static int clampi(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static float clampf01(float v)
{
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

static float smooth(float v)
{
    return v * v * (3.0f - 2.0f * v);
}

/* One channel value 0..1 (already white-balanced) through the tone stages.
 * Every stage is monotonic and maps 0->0, 1->1 apart from exposure, so the
 * whole curve is monotonic. */
static float tone_curve(float v, const picture_params_t *p, float expo)
{
    v = clampf01(v * expo);
    if (p->shadows) {           /* bump peaking at 1/3, slope stays >= 0.5 */
        v += 1.5f * (p->shadows / 100.0f) * v * (1.0f - v) * (1.0f - v);
    }
    if (p->highlights) {        /* bump peaking at 2/3 */
        v += 1.5f * (p->highlights / 100.0f) * v * v * (1.0f - v);
    }
    v = clampf01(v);
    if (p->gamma != 100) {
        v = powf(v, 100.0f / (float)p->gamma);
    }
    if (p->contrast > 0) {      /* lerp toward smoothstep twice: mid slope up to 2.25 */
        float c = p->contrast / 100.0f;
        v += c * (smooth(v) - v);
        v += c * (smooth(v) - v);
    } else if (p->contrast < 0) {   /* flatten around mid grey: slope down to 0.4 */
        v = 0.5f + (v - 0.5f) * (1.0f + 0.6f * (p->contrast / 100.0f));
    }
    return clampf01(v);
}

static uint8_t quant(float v, int maxv)
{
    return (uint8_t)clampi((int)(v * (float)maxv + 0.5f), 0, maxv);
}

static void build(pic_tab_t *t, const picture_params_t *p)
{
    float expo = p->exposure ? exp2f(1.5f * (p->exposure / 100.0f)) : 1.0f;
    float w = p->warmth / 100.0f, ti = p->tint / 100.0f;
    /* white balance as channel gains before the tone curve (like a camera) */
    float gr = 1.0f + 0.20f * w + 0.06f * ti;
    float gg = 1.0f - 0.12f * ti;
    float gb = 1.0f - 0.20f * w + 0.06f * ti;

    for (int i = 0; i < 32; i++) {
        float v = i / 31.0f;
        t->lr[i] = quant(tone_curve(v * gr, p, expo), 31);
        t->lb[i] = quant(tone_curve(v * gb, p, expo), 31);
    }
    for (int i = 0; i < 64; i++) {
        t->lg[i] = quant(tone_curve((i / 63.0f) * gg, p, expo), 63);
    }
    if (p->warmth == 0 && p->tint == 0) {
        /* Neutral balance: a grey (g6 >> 1 == r5 == b5) must stay grey. R and
         * B share one curve already; pin each green pair to its red value.
         * Off by at most one 6-bit step, and monotonicity is kept. */
        for (int i = 0; i < 32; i++) {
            int lo = 2 * t->lr[i];
            t->lg[2 * i] = (uint8_t)clampi(t->lg[2 * i], lo, lo + 1);
            t->lg[2 * i + 1] = (uint8_t)clampi(t->lg[2 * i + 1], lo, lo + 1);
        }
    }
    t->tone = FORCE || p->exposure || p->contrast || p->gamma != 100 ||
              p->highlights || p->shadows || p->warmth || p->tint;
    t->color = FORCE || p->sat != 100 || p->vibrance;
    t->k_sat = (int16_t)(p->sat * 256 / 100);
    t->vib = (int16_t)(p->vibrance * 256 / 100);
    t->sharp = (int16_t)(p->sharpen * 3072 / 1000);   /* 100 -> unsharp amount 1.5 */
    t->any = t->tone || t->color || t->sharp;
}

void picture_set(const picture_params_t *in)
{
    picture_params_t p = *in;
    p.exposure = clampi(p.exposure, -100, 100);
    p.contrast = clampi(p.contrast, -100, 100);
    p.gamma = clampi(p.gamma, 50, 200);
    p.highlights = clampi(p.highlights, -100, 100);
    p.shadows = clampi(p.shadows, -100, 100);
    p.warmth = clampi(p.warmth, -100, 100);
    p.tint = clampi(p.tint, -100, 100);
    p.vibrance = clampi(p.vibrance, -100, 100);
    p.sat = clampi(p.sat, 0, 200);
    p.sharpen = clampi(p.sharpen, 0, 100);

    pic_tab_t *cur = atomic_load(&s_cur);
    pic_tab_t *idle = (cur == &s_tab[0]) ? &s_tab[1] : &s_tab[0];
    build(idle, &p);
    atomic_store(&s_cur, idle);
}

bool picture_is_identity(void)
{
    pic_tab_t *t = atomic_load(&s_cur);
    return !t || !t->any;
}

static inline int clamp8(int v)
{
    return v < 0 ? 0 : (v > 255 ? 255 : v);
}

static inline uint16_t pack8(int r, int g, int b)
{
    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

/* Tone LUTs, then saturation/vibrance around luma */
static uint16_t map_px(const pic_tab_t *t, uint16_t c)
{
    int r5 = c >> 11, g6 = (c >> 5) & 0x3F, b5 = c & 0x1F;
    if (t->tone) {
        r5 = t->lr[r5];
        g6 = t->lg[g6];
        b5 = t->lb[b5];
    }
    if (t->color && !(r5 == b5 && (g6 >> 1) == r5)) {   /* greys have no chroma */
        int r = (r5 << 3) | (r5 >> 2), g = (g6 << 2) | (g6 >> 4), b = (b5 << 3) | (b5 >> 2);
        int y = (77 * r + 150 * g + 29 * b) >> 8;
        int k = t->k_sat;
        if (t->vib) {
            int mx = r > g ? r : g, mn = r < g ? r : g;
            mx = mx > b ? mx : b;
            mn = mn < b ? mn : b;
            /* full effect on dull colours, none on fully saturated ones */
            int f = 256 + ((t->vib * (255 - (mx - mn)) * 257) >> 16);
            k = (k * f) >> 8;
        }
        r = clamp8(y + (((r - y) * k) >> 8));
        g = clamp8(y + (((g - y) * k) >> 8));
        b = clamp8(y + (((b - y) * k) >> 8));
        return pack8(r, g, b);
    }
    return (uint16_t)((r5 << 11) | (g6 << 5) | b5);
}

static inline int luma(uint16_t c)
{
    int r5 = c >> 11, g6 = (c >> 5) & 0x3F, b5 = c & 0x1F;
    int r = (r5 << 3) | (r5 >> 2), g = (g6 << 2) | (g6 >> 4), b = (b5 << 3) | (b5 >> 2);
    return (77 * r + 150 * g + 29 * b) >> 8;
}

static void luma_row(uint8_t *dst, const uint16_t *src, int w)
{
    uint16_t last = src[0];
    uint8_t ly = (uint8_t)luma(last);
    for (int x = 0; x < w; x++) {
        if (src[x] != last) {
            last = src[x];
            ly = (uint8_t)luma(last);
        }
        dst[x] = ly;
    }
}

/* Unsharp mask on luma: delta = k * (4Y - left - right - up - down), added
 * equally to R, G and B so edges get crisper without colour fringes. Rows
 * and columns past the strip edge repeat the edge (strips are rendered
 * independently, so there is nothing else to read). */
static void sharpen(uint16_t *px, int w, int h, int k)
{
    if (w < 1 || w > PICTURE_MAX_W) {
        return;
    }
    uint8_t *up = s_y[0], *cur = s_y[1], *dn = s_y[2];
    luma_row(cur, px, w);
    for (int y = 0; y < h; y++) {
        const uint8_t *u = y > 0 ? up : cur;
        const uint8_t *d = cur;
        if (y + 1 < h) {
            luma_row(dn, px + (y + 1) * w, w);
            d = dn;
        }
        uint16_t *row = px + y * w;
        for (int x = 0; x < w; x++) {
            int c = cur[x];
            int l = x > 0 ? cur[x - 1] : c;
            int r = x + 1 < w ? cur[x + 1] : c;
            int lap = 4 * c - l - r - u[x] - d[x];
            if (lap == 0) {
                continue;                       /* flat UI areas: nothing to do */
            }
            int delta = (lap * k + 512) >> 10;
            if (delta == 0) {
                continue;
            }
            uint16_t p = row[x];
            int r5 = p >> 11, g6 = (p >> 5) & 0x3F, b5 = p & 0x1F;
            int rr = (r5 << 3) | (r5 >> 2), gg = (g6 << 2) | (g6 >> 4), bb = (b5 << 3) | (b5 >> 2);
            row[x] = pack8(clamp8(rr + delta), clamp8(gg + delta), clamp8(bb + delta));
        }
        uint8_t *tmp = up;
        up = cur;
        cur = dn;
        dn = tmp;
    }
}

void picture_apply(uint16_t *px, int w, int h)
{
    const pic_tab_t *t = atomic_load(&s_cur);
    if (!t || !t->any || w <= 0 || h <= 0) {
        return;
    }
    if (t->tone || t->color) {
        size_t n = (size_t)w * (size_t)h;
        /* UI areas are long runs of one colour: cache the last conversion */
        uint16_t last_in = px[0], last_out = map_px(t, px[0]);
        for (size_t i = 0; i < n; i++) {
            if (px[i] != last_in) {
                last_in = px[i];
                last_out = map_px(t, last_in);
            }
            px[i] = last_out;
        }
    }
    if (t->sharp) {
        sharpen(px, w, h, t->sharp);
    }
}
