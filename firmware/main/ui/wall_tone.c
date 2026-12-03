#include "wall_tone.h"

#include <math.h>
#include <string.h>

/* Region rectangles on the 240x320 lock screen (screen_clock.c layout). */
static const struct { int x0, y0, x1, y1; } k_reg[WT_REGIONS] = {
    [WT_STATUS] = { 0, 0, 240, 22 },
    [WT_TIME]   = { 0, 150, 216, 238 },
    [WT_DATE]   = { 0, 238, 210, 312 },
    [WT_ICONS]  = { 140, 284, 240, 320 },
};

#define BINS 24      /* 15 degree hue families */

static void rgb_of(uint16_t c, int *r, int *g, int *b)
{
    *r = ((c >> 11) & 0x1F) * 255 / 31;
    *g = ((c >> 5) & 0x3F) * 255 / 63;
    *b = (c & 0x1F) * 255 / 31;
}

static void hsv_of(int r, int g, int b, float *h, float *s, float *v)
{
    int mx = r > g ? (r > b ? r : b) : (g > b ? g : b);
    int mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
    float d = (float)(mx - mn);
    *v = mx / 255.0f;
    *s = mx ? d / mx : 0.0f;
    if (d < 1.0f) { *h = 0; return; }
    if (mx == r)      *h = 60.0f * fmodf((g - b) / d, 6.0f);
    else if (mx == g) *h = 60.0f * ((b - r) / d + 2.0f);
    else              *h = 60.0f * ((r - g) / d + 4.0f);
    if (*h < 0) *h += 360.0f;
}

static uint32_t rgb_of_hsv(float h, float s, float v)
{
    float c = v * s, x = c * (1 - fabsf(fmodf(h / 60.0f, 2) - 1)), m = v - c;
    float r = 0, g = 0, b = 0;
    if (h < 60)       { r = c; g = x; }
    else if (h < 120) { r = x; g = c; }
    else if (h < 180) { g = c; b = x; }
    else if (h < 240) { g = x; b = c; }
    else if (h < 300) { r = x; b = c; }
    else              { r = c; b = x; }
    return ((uint32_t)((r + m) * 255) << 16) | ((uint32_t)((g + m) * 255) << 8) | (uint32_t)((b + m) * 255);
}

void wall_tone_analyze(const uint16_t *px, int w, int h, wall_tone_t *out)
{
    memset(out, 0, sizeof(*out));
    if (!px || w != 240 || h != 320) {
        return;
    }
    static float wsum[BINS], hx[BINS], hy[BINS], sv[BINS], vv[BINS];
    memset(wsum, 0, sizeof(wsum)); memset(hx, 0, sizeof(hx)); memset(hy, 0, sizeof(hy));
    memset(sv, 0, sizeof(sv)); memset(vv, 0, sizeof(vv));
    uint32_t lsum[WT_REGIONS] = {0}, lcnt[WT_REGIONS] = {0};
    float total = 0;

    for (int y = 1; y < h; y += 3) {
        for (int x = 1; x < w; x += 3) {
            int r, g, b;
            rgb_of(px[y * w + x], &r, &g, &b);
            int luma = (r * 54 + g * 183 + b * 19) >> 8;          /* Rec.709 */
            for (int k = 0; k < WT_REGIONS; k++) {
                if (x >= k_reg[k].x0 && x < k_reg[k].x1 && y >= k_reg[k].y0 && y < k_reg[k].y1) {
                    lsum[k] += (uint32_t)luma;
                    lcnt[k]++;
                }
            }
            float hh, ss, vvv;
            hsv_of(r, g, b, &hh, &ss, &vvv);
            float chroma = ss * vvv;                 /* 0..1 */
            if (chroma < 0.12f || vvv < 0.15f) continue;
            /* Material-ish scoring: vivid, mid-bright colours dominate; tiny
             * specks of neon do not beat a big blue sky. */
            float wgt = chroma * chroma * (1.0f - fabsf(vvv - 0.65f));
            int bin = (int)(hh / (360.0f / BINS)) % BINS;
            wsum[bin] += wgt;
            hx[bin] += wgt * cosf(hh * 0.0174533f);
            hy[bin] += wgt * sinf(hh * 0.0174533f);
            sv[bin] += wgt * ss;
            vv[bin] += wgt * vvv;
            total += wgt;
        }
    }
    for (int k = 0; k < WT_REGIONS; k++) {
        out->luma[k] = lcnt[k] ? (uint8_t)(lsum[k] / lcnt[k]) : 0;
    }
    out->valid = true;

    /* best hue family = bin + its two neighbours */
    int best = -1;
    float best_w = 0;
    for (int i = 0; i < BINS; i++) {
        float s3 = wsum[i] + 0.5f * (wsum[(i + 1) % BINS] + wsum[(i + BINS - 1) % BINS]);
        if (s3 > best_w) { best_w = s3; best = i; }
    }
    /* a grey / monochrome wallpaper has no meaningful accent */
    if (best < 0 || best_w < 2.0f || best_w < total * 0.15f) {
        return;
    }
    float hue = atan2f(hy[best], hx[best]) * 57.29578f;
    if (hue < 0) hue += 360.0f;
    float sat = sv[best] / wsum[best];
    /* Usable as an accent on black and behind white text: saturated and
     * bright, but never neon-white. */
    if (sat < 0.60f) sat = 0.60f;
    if (sat > 0.95f) sat = 0.95f;
    float val = 0.86f;
    if (hue > 45.0f && hue < 75.0f) val = 0.80f;   /* yellows: keep white text legible */
    out->accent = rgb_of_hsv(hue, sat, val);
    out->accent_ok = true;
}
