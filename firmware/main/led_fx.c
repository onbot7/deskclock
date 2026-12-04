/* LED ring effects as pure math (see led_fx.h). Our own set, written for a
 * 7-pixel ring under a diffuser (ideas inspired by WLED's catalogue, no code
 * from it). */
#include "led_fx.h"

#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* this frame's inputs, set by led_fx_render() */
static const led_fx_in_t *s_in;

/* ---- colour helpers ------------------------------------------------------ */

/* "custom" palette: effects' saturation is scaled to the picked colour's
 * (set around each effect render; 1 otherwise) */
static float s_sat_scale = 1.0f;

static void hsv2rgb(float h, float s, float v, float *r, float *g, float *b)
{
    s = fminf(1.0f, s * s_sat_scale);
    h = fmodf(h, 360.0f);
    if (h < 0) {
        h += 360.0f;
    }
    float c = v * s;
    float x = c * (1.0f - fabsf(fmodf(h / 60.0f, 2.0f) - 1.0f));
    float m = v - c;
    float rr = 0, gg = 0, bb = 0;
    if (h < 60)       { rr = c; gg = x; }
    else if (h < 120) { rr = x; gg = c; }
    else if (h < 180) { gg = c; bb = x; }
    else if (h < 240) { gg = x; bb = c; }
    else if (h < 300) { rr = x; bb = c; }
    else              { rr = c; bb = x; }
    *r = rr + m;
    *g = gg + m;
    *b = bb + m;
}

static void fill(float out[LED_COUNT][3], float h, float s, float v)
{
    for (int i = 0; i < LED_COUNT; i++) {
        hsv2rgb(h, s, v, &out[i][0], &out[i][1], &out[i][2]);
    }
}

/* the picked colour as hue 0..360 and saturation 0..1 */
static void custom_hs(float *hue, float *sat)
{
    int c = s_in->custom_rgb;
    float r = ((c >> 16) & 0xFF) / 255.0f, g = ((c >> 8) & 0xFF) / 255.0f,
          b = (c & 0xFF) / 255.0f;
    float mx = fmaxf(r, fmaxf(g, b)), mn = fminf(r, fminf(g, b)), d = mx - mn;
    float h = 0;
    if (d > 1e-4f) {
        if (mx == r) h = 60.0f * fmodf((g - b) / d, 6.0f);
        else if (mx == g) h = 60.0f * ((b - r) / d + 2.0f);
        else h = 60.0f * ((r - g) / d + 4.0f);
    }
    *hue = h < 0 ? h + 360.0f : h;
    *sat = mx > 1e-4f ? d / mx : 0.0f;
}

/* "album": the cover's main colours; none (grey cover, no art) = accent blue */
static int album_cols(float h[3], float sat[3])
{
    int n = s_in->album_n;
    for (int i = 0; i < n; i++) {
        h[i] = s_in->album_h[i];
        sat[i] = s_in->album_s[i];
    }
    if (n == 0) {
        h[0] = 200.0f, sat[0] = 0.8f, n = 1;
    }
    return n;
}

static void palette_range(const char *palette, float *base, float *span)
{
    if (strcmp(palette, "album") == 0) {
        float h[3], sat[3];
        int n = album_cols(h, sat);
        float a = h[0], b = h[n > 1 ? 1 : 0];
        float d = fmodf(b - a + 540.0f, 360.0f) - 180.0f;    /* shortest way from 1st to 2nd */
        *base = d >= 0 ? a : a + d;
        *span = fabsf(d) < 24.0f ? 24.0f : fabsf(d);
        if (fabsf(d) < 24.0f) *base = a - 12.0f;
    } else if (strcmp(palette, "custom") == 0) {
        float h, sat;
        custom_hs(&h, &sat);
        *base = h - 12.0f;          /* single-colour effects use base + span/2: exactly h */
        *span = 24.0f;
    } else if (strcmp(palette, "warm") == 0) {
        *base = 0; *span = 55;
    } else if (strcmp(palette, "cool") == 0) {
        *base = 165; *span = 115;
    } else if (strcmp(palette, "forest") == 0) {
        *base = 80; *span = 70;
    } else {
        *base = 0; *span = 360;
    }
}

static float hash1(int n)
{
    uint32_t x = (uint32_t)n * 2654435761u;
    x ^= x >> 15;
    return (x & 0xffff) / 65535.0f;
}

/* ---- effects ------------------------------------------------------------- */
/* Our own set, written for a 7-pixel ring under a diffuser (ideas inspired by
 * WLED's catalogue, no code from it). Each is a pure function of time t (s),
 * speed sp, intensity v and the palette's hue range. */

typedef void (*effect_fn)(const char *palette, float t, float speed,
                          float intensity, float out[LED_COUNT][3]);

#define E(name, fn, pal) { name, fn, pal }
#define RGB(i) &o[i][0], &o[i][1], &o[i][2]

/* ring distance between pixel i and a fractional position, 0..3.5 */
static float ring_d(int i, float pos)
{
    float d = fabsf(fmodf((float)i - pos + LED_COUNT * 8.0f, (float)LED_COUNT));
    return fminf(d, LED_COUNT - d);
}

/* smooth value noise in 0..1 (seeded by k), for flicker */
static float vnoise(float x, int k)
{
    int i = (int)floorf(x);
    float f = x - i, u = f * f * (3.0f - 2.0f * f);
    return hash1(i * 101 + k * 7919) * (1.0f - u) + hash1((i + 1) * 101 + k * 7919) * u;
}

static void fx_solid(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    (void)t; (void)sp;
    float b, s; palette_range(p, &b, &s);
    fill(o, b + s * 0.5f, 0.85f, v);
}

static void fx_breathe(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    float b, s; palette_range(p, &b, &s);
    float x = 0.5f - 0.5f * cosf(t * sp * 1.3f);
    fill(o, b + s * 0.5f, 0.85f, v * (0.08f + 0.92f * x * x));
}

static void fx_colorloop(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    float b, s; palette_range(p, &b, &s);
    fill(o, b + fmodf(t * sp * 30.0f, s), 0.9f, v);
}

static void fx_rainbow(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    float b, s; palette_range(p, &b, &s);
    for (int i = 0; i < LED_COUNT; i++) {
        /* the moving term wraps inside the span, so narrow palettes never
         * drift into hues outside it (a full wheel wraps the same way) */
        hsv2rgb(b + fmodf(i * s / LED_COUNT + t * sp * 25.0f, s), 0.95f, v, RGB(i));
    }
}

/* a bright head circling with a fading tail */
static void fx_comet(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    float b, s; palette_range(p, &b, &s);
    float head = fmodf(t * sp * 3.0f, (float)LED_COUNT);
    for (int i = 0; i < LED_COUNT; i++) {
        float behind = fmodf(head - i + LED_COUNT, (float)LED_COUNT);   /* 0 = head */
        float k = behind < 0.5f ? 1.0f - behind : powf(0.45f, behind);
        hsv2rgb(b + s * (0.5f - 0.08f * behind), 0.9f - 0.1f * k, v * k, RGB(i));
    }
}

/* two dots chasing each other, smoothly crossfading between pixels */
static void fx_chase(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    float b, s; palette_range(p, &b, &s);
    float pos = fmodf(t * sp * 2.0f, (float)LED_COUNT);
    for (int i = 0; i < LED_COUNT; i++) {
        float d1 = ring_d(i, pos), d2 = ring_d(i, pos + LED_COUNT / 2.0f);
        float k1 = fmaxf(0.0f, 1.0f - d1), k2 = fmaxf(0.0f, 1.0f - d2);
        hsv2rgb(b + s * (k1 >= k2 ? 0.3f : 0.7f), 0.9f, v * fmaxf(k1, k2), RGB(i));
    }
}

/* each pixel fades in and out on its own clock, random palette colours */
static void fx_twinkle(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    float b, s; palette_range(p, &b, &s);
    for (int i = 0; i < LED_COUNT; i++) {
        float rate = 0.35f + 0.5f * hash1(i * 53);
        float ph = t * sp * rate + hash1(i * 977);
        int cycle = (int)floorf(ph);
        float x = sinf((ph - cycle) * (float)M_PI);
        hsv2rgb(b + s * hash1(i * 31 + cycle * 17), 0.75f, v * x * x * x, RGB(i));
    }
}

/* a soft beam sweeping around, like a lighthouse seen from the side */
static void fx_lighthouse(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    float b, s; palette_range(p, &b, &s);
    float pos = fmodf(t * sp * 2.2f, (float)LED_COUNT);
    for (int i = 0; i < LED_COUNT; i++) {
        float k = expf(-ring_d(i, pos) * ring_d(i, pos) * 0.9f);
        hsv2rgb(b + s * 0.5f, 0.6f * (1.0f - k) + 0.3f, v * (0.05f + 0.95f * k), RGB(i));
    }
}

/* a pulse starting at a random pixel and running out both ways */
static void fx_ripple(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    float b, s; palette_range(p, &b, &s);
    float ph = t * sp * 0.7f;
    int n = (int)floorf(ph);
    float r = (ph - n) * 4.5f;                       /* radius 0..4.5 pixels */
    int origin = (int)(hash1(n * 13) * LED_COUNT);
    float hue = b + s * hash1(n * 29);
    for (int i = 0; i < LED_COUNT; i++) {
        float d = fabsf(ring_d(i, (float)origin) - r);
        float k = fmaxf(0.0f, 1.0f - d) * (1.0f - r / 4.5f);
        hsv2rgb(hue, 0.85f, v * k, RGB(i));
    }
}

/* rolling waves of colour across the ring */
static void fx_ocean(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    float b, s; palette_range(p, &b, &s);
    for (int i = 0; i < LED_COUNT; i++) {
        float w1 = sinf(i * 0.9f - t * sp * 1.6f), w2 = sinf(i * 1.7f + t * sp * 0.9f);
        float w = 0.5f + 0.25f * (w1 + w2);
        hsv2rgb(b + s * w, 0.85f, v * (0.35f + 0.65f * w), RGB(i));
    }
}

/* embers: warm flicker with heat drifting between neighbours */
static void fx_fire(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    (void)p;
    for (int i = 0; i < LED_COUNT; i++) {
        float heat = 0.55f * vnoise(t * sp * 6.0f, i) + 0.30f * vnoise(t * sp * 2.3f, i + 50) +
                     0.15f * vnoise(t * sp * 6.0f, (i + 1) % LED_COUNT);
        heat = fminf(1.0f, heat * 1.25f);
        /* deep red -> orange -> yellow-white as it gets hotter */
        hsv2rgb(4.0f + 42.0f * heat * heat, 1.0f - 0.35f * heat * heat * heat, v * (0.12f + 0.88f * heat), RGB(i));
    }
}

/* one calm flame: the whole ring flickers together, warm white */
static void fx_candle(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    (void)p;
    float f = 0.65f * vnoise(t * sp * 3.0f, 1) + 0.35f * vnoise(t * sp * 9.0f, 2);
    float k = 0.45f + 0.55f * f;
    for (int i = 0; i < LED_COUNT; i++) {
        float local = 0.9f + 0.1f * vnoise(t * sp * 5.0f, 10 + i);
        hsv2rgb(30.0f + 6.0f * f, 0.78f, v * k * local, RGB(i));
    }
}

/* slow curtains of green, teal and violet */
static void fx_aurora(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    (void)p;
    for (int i = 0; i < LED_COUNT; i++) {
        float a = 0.5f + 0.5f * sinf(i * 0.8f + t * sp * 0.55f);
        float c = 0.5f + 0.5f * sinf(i * 1.3f - t * sp * 0.33f + 1.7f);
        float hue = 130.0f + 150.0f * c * c;          /* green .. violet */
        hsv2rgb(hue, 0.85f, v * (0.15f + 0.85f * a * a), RGB(i));
    }
}

/* layered sines on angle and time, mapped through the palette */
static void fx_plasma(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    float b, s; palette_range(p, &b, &s);
    for (int i = 0; i < LED_COUNT; i++) {
        float a = (float)i / LED_COUNT * 2.0f * (float)M_PI;
        float x = sinf(a + t * sp) + sinf(2.0f * a - t * sp * 0.7f) + sinf(a * 0.5f + t * sp * 1.3f);
        float w = 0.5f + x / 6.0f;
        hsv2rgb(b + s * w, 0.9f, v * (0.4f + 0.6f * w), RGB(i));
    }
}

/* lub-dub, then rest */
static void fx_heartbeat(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    float b, s; palette_range(p, &b, &s);
    float ph = fmodf(t * sp * 0.9f, 1.0f);
    float k = expf(-powf((ph - 0.08f) * 22.0f, 2)) + 0.7f * expf(-powf((ph - 0.28f) * 22.0f, 2));
    /* the palette's middle (it used the first hue, so default, warm and album
     * all beat the same red); the full wheel keeps a heart red */
    float hue = s >= 359.0f ? 350.0f : b + s * 0.5f;
    fill(o, hue, 0.95f, v * (0.06f + 0.94f * fminf(1.0f, k)));
}

/* attention: two quick flashes, then a short rest (alerts, focus timer) */
static void fx_flash(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    float b, s; palette_range(p, &b, &s);
    (void)sp;
    float ph = fmodf(t * 1.6f, 1.0f);
    bool on = ph < 0.12f || (ph > 0.24f && ph < 0.36f);
    fill(o, b + s * 0.5f, 0.9f, on ? v : v * 0.04f);
}

/* ---- groove: FreqMatrix and spectrum ---------------------------------------
 * No audio reaches the clock. While music plays these follow the track's
 * beat grid when one is known (the song map's tempo or the app's tap tempo,
 * at the synced position); otherwise their own beat clock, tempo set by the
 * speed slider (~70..150 BPM). Nothing playing: idle glow. */
static bool beat_now(float t, float sp, float *beats)
{
    if (!s_in->playing) {
        return false;
    }
    if (s_in->beat_ms > 0) {
        *beats = (float)s_in->beat_n + (float)s_in->since_beat / (float)s_in->beat_ms;
        return true;
    }
    float bpm = 60.0f + 45.0f * sp;                  /* sp 0.25..2 -> ~71..150 */
    *beats = t * bpm / 60.0f;
    return true;
}

static int mod4(int n)
{
    return ((n % 4) + 4) % 4;                       /* beat numbers can be negative */
}

/* sharp attack on the beat, decaying until the next */
static float beat_env(float beats)
{
    float f = beats - floorf(beats);
    return expf(-f * 4.5f);
}

/* spectrum: 7 bars bouncing on the beat; heights vary per beat, bass (pixel
 * 0) hits hardest on the downbeat */
static void fx_spectrum(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    float beats;
    if (!beat_now(t, sp, &beats)) {
        fx_breathe(p, t, sp * 0.4f, v * 0.3f, o);
        return;
    }
    float b, s; palette_range(p, &b, &s);
    bool rainbow = strcmp(p, "default") == 0;
    int n = (int)floorf(beats);
    float env = beat_env(beats);
    bool down = mod4(n) == 0;
    for (int i = 0; i < LED_COUNT; i++) {
        float h = 0.35f + 0.65f * hash1(n * 31 + i * 7);
        if (i == 0) h = down ? 1.0f : 0.8f;                /* kick */
        float l = fminf(1.0f, h * env + 0.06f);
        float hue = rainbow ? i * 42.0f : b + s * i / (LED_COUNT - 1);
        hsv2rgb(hue, 0.95f, v * l * l, RGB(i));
    }
}

/* FreqMatrix: each beat sends a pulse in from pixel 0 that flows around the
 * ring; the colour steps on every bar (4 beats) */
static void fx_freqmatrix(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    float beats;
    if (!beat_now(t, sp, &beats)) {
        fx_breathe(p, t, sp * 0.4f, v * 0.3f, o);
        return;
    }
    float b, s; palette_range(p, &b, &s);
    bool rainbow = strcmp(p, "default") == 0;
    for (int i = 0; i < LED_COUNT; i++) {
        /* pixel i shows the beat that left pixel 0 i/2 beats ago */
        float bt = beats - i * 0.5f;
        if (bt < 0 && s_in->beat_ms == 0) {
            o[i][0] = o[i][1] = o[i][2] = 0;     /* free clock: the first pulses are on their way */
            continue;
        }
        int n = (int)floorf(bt), bar = (n - mod4(n)) / 4;
        float hue = rainbow ? fmodf(bar * 137.5f, 360.0f) : b + s * hash1(bar * 13);
        float env = beat_env(bt);
        hsv2rgb(hue + mod4(n) * 8.0f, 0.95f, v * (0.05f + 0.95f * env * env), RGB(i));
    }
}

/* ---- song: follows the track's shape from its synced lyrics ----------------
 * The phone sends a song map (feeds/songmap.h): each part of the song gets a
 * colour (the chorus always the same one), the ring crossfades with a flash
 * when the song moves into a new part, and every lyric line sends a pulse
 * round the ring. Breaks go calm. No map (no synced lyrics): the groove. */
/* A part's colour, from the palette: the chorus (key 1) its middle, verses
 * (2..) stepping across its range, intros/breaks (0) its start, dimmed.
 * Before this only album and custom were read: default, warm, cool and
 * forest all gave the same fixed colours. */
static void song_colour(const char *p, int key, float rgb[3])
{
    float hue, sat = 0.9f, val = key == 0 ? 0.35f : 1.0f;
    if (strcmp(p, "album") == 0) {
        /* chorus: the cover's main colour; parts: its others; breaks: dim main */
        float h[3], s[3];
        int n = album_cols(h, s);
        int idx = key <= 1 ? 0 : (key - 1) % n;
        hue = h[idx] + (key > n ? 18.0f * (key / n) : 0.0f);
        sat = fmaxf(0.55f, s[idx]);
    } else if (strcmp(p, "custom") == 0) {
        float h, s;
        custom_hs(&h, &s);
        hue = h + (key == 1 ? 0.0f : key == 0 ? -25.0f : (key % 2 ? 20.0f : -15.0f));
        val = key == 0 ? 0.35f : key == 1 ? 1.0f : 0.75f;
    } else {
        float b, s;
        palette_range(p, &b, &s);
        if (s >= 359.0f) {
            /* full wheel: chorus magenta, breaks blue, verses round the wheel */
            hue = key == 0 ? 225.0f : key == 1 ? 330.0f : fmodf(40.0f + key * 137.5f, 360.0f);
        } else {
            /* verses step by the golden ratio inside the range */
            float f = key == 0 ? 0.0f : key == 1 ? 0.5f : fmodf(0.15f + (key - 2) * 0.618f, 1.0f);
            hue = b + s * f;
        }
    }
    hsv2rgb(hue, sat, val, &rgb[0], &rgb[1], &rgb[2]);
}

static void fx_song(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    if (!s_in->playing) {
        fx_breathe(p, t, sp * 0.4f, v * 0.3f, o);
        return;
    }
    int key = s_in->song_key, prev = s_in->song_prev;
    uint32_t since_sec = s_in->since_sec, since_line = s_in->since_line;
    if (!s_in->song_map && s_in->beat_ms == 0) {
        fx_freqmatrix(p, t, sp, v, o);            /* no synced lyrics, no tempo: groove */
        return;
    }
    if (!s_in->song_map) {
        key = prev = 1;                           /* tap tempo only: one colour, on the beat */
        since_sec = since_line = UINT32_MAX;
    }
    float a[3], b[3];
    song_colour(p, prev, a);
    song_colour(p, key, b);
    float mix = since_sec == UINT32_MAX ? 1.0f : fminf(1.0f, since_sec / 800.0f);
    float flash = since_sec == UINT32_MAX ? 0.0f : expf(-(float)since_sec / 250.0f) * 0.7f;
    /* The beat: every pixel peaks on the beat itself (since_beat = 0) and
     * decays with ~0.3 of a beat, at most 150 ms, so it reads as a hit at any
     * tempo; the bar's first beat hits hardest. (It used to light the middle
     * pixel first and the others up to 0.13 beat later, which smeared every
     * hit late, and breaks ignored the beat.) */
    float beat = 0.0f;
    if (s_in->beat_ms > 0) {
        float tau = fminf(150.0f, 0.3f * (float)s_in->beat_ms);
        beat = expf(-(float)s_in->since_beat / tau) * (mod4(s_in->beat_n) == 0 ? 1.0f : 0.7f);
    }
    for (int i = 0; i < LED_COUNT; i++) {
        float env = beat;
        if (s_in->beat_ms == 0 && since_line != UINT32_MAX && since_line >= (uint32_t)(i * 45)) {
            /* no tempo: the lyric line, a pulse sweeping round (pixel i 45 ms after i-1) */
            env = expf(-(float)(since_line - i * 45) / 380.0f);
        }
        float lvl = key == 0 ? 0.2f + 0.12f * sinf(t * 1.5f + i) + 0.5f * env
                             : 0.22f + 0.78f * env;
        for (int c = 0; c < 3; c++) {
            float col = a[c] * (1.0f - mix) + b[c] * mix;
            o[i][c] = v * fminf(1.0f, col * lvl + flash);
        }
    }
}

/* ---- slow, smooth effects for the diffuser (2.1.4) ------------------------ */

/* sunrise: deep red -> amber -> warm white and back, one slow swell (~40 s
 * at the middle speed), the ring rising a little unevenly */
static void fx_sunrise(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    (void)p;
    for (int i = 0; i < LED_COUNT; i++) {
        float k = 0.5f - 0.5f * cosf(t * sp * 0.14f + i * 0.12f);
        k = k * k * (3.0f - 2.0f * k);
        hsv2rgb(2.0f + 38.0f * k, 1.0f - 0.6f * k * k, v * (0.1f + 0.9f * k), RGB(i));
    }
}

/* tide: two tones from the palette's ends, their mix rolling round the ring
 * while a second, slower swell lifts and lowers the brightness */
static void fx_tide(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    float b, s; palette_range(p, &b, &s);
    float A[3], B[3];
    hsv2rgb(b + s * 0.1f, 0.9f, 1.0f, &A[0], &A[1], &A[2]);
    hsv2rgb(b + s * 0.9f, 0.9f, 1.0f, &B[0], &B[1], &B[2]);
    for (int i = 0; i < LED_COUNT; i++) {
        float a = (float)i / LED_COUNT * 2.0f * (float)M_PI;
        float w = 0.5f + 0.5f * sinf(a - t * sp * 0.7f);
        float lvl = 0.35f + 0.65f * (0.5f + 0.5f * sinf(2.0f * a + t * sp * 0.45f));
        for (int c = 0; c < 3; c++) {
            o[i][c] = v * lvl * (A[c] * (1.0f - w) + B[c] * w);
        }
    }
}

/* meteor: a white-hot head easing in from pixel to pixel, its long tail
 * cooling into the palette and glinting as it fades */
static void fx_meteor(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    float b, s; palette_range(p, &b, &s);
    float head = fmodf(t * sp * 2.0f, (float)LED_COUNT);
    for (int i = 0; i < LED_COUNT; i++) {
        float behind = fmodf(head - i + LED_COUNT, (float)LED_COUNT);   /* 0 = head */
        float k = behind < 1.0f ? 1.0f - 0.3f * behind
                                : 0.7f * expf(-(behind - 1.0f) * 0.55f) * (0.7f + 0.3f * vnoise(t * sp * 4.0f, i + 20));
        float ahead = LED_COUNT - behind;                               /* the head arriving */
        if (ahead < 1.0f) {
            k = fmaxf(k, 1.0f - ahead);
        }
        float tailpos = fminf(behind, 5.0f);
        hsv2rgb(b + s * (0.7f - 0.08f * tailpos), 0.35f + 0.55f * fminf(1.0f, behind), v * k, RGB(i));
    }
}

/* shimmer: a soft glow where pixels now and then brighten towards white
 * and fade back slowly (a gentle sparkle that does not flicker) */
static void fx_shimmer(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    float b, s; palette_range(p, &b, &s);
    for (int i = 0; i < LED_COUNT; i++) {
        float rate = 0.25f + 0.35f * hash1(i * 71);
        float ph = t * sp * rate + hash1(i * 13);
        int cyc = (int)floorf(ph);
        float f = ph - cyc;
        float env = hash1(i * 37 + cyc * 101) > 0.35f
                        ? (f < 0.08f ? f / 0.08f : expf(-(f - 0.08f) * 3.5f)) : 0.0f;
        float hue = b + s * hash1(i * 7 + cyc * 3);
        hsv2rgb(hue, 0.85f - 0.55f * env, v * (0.18f + 0.82f * env), RGB(i));
    }
}

/* spin: the palette as a smooth gradient round the ring, slowly turning */
static void fx_spin(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    float b, s; palette_range(p, &b, &s);
    for (int i = 0; i < LED_COUNT; i++) {
        float x = (float)i / LED_COUNT + t * sp * 0.12f;
        float f = 0.5f - 0.5f * cosf(2.0f * (float)M_PI * x);           /* there and back: no seam */
        float hue = s >= 359.0f ? 360.0f * x : b + s * f;
        hsv2rgb(hue, 0.9f, v * (0.75f + 0.25f * f), RGB(i));
    }
}

/* pulse: soft waves of light running out from pixel 0 both ways round */
static void fx_pulse(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    float b, s; palette_range(p, &b, &s);
    for (int i = 0; i < LED_COUNT; i++) {
        float d = ring_d(i, 0.0f) / (LED_COUNT / 2.0f);                 /* 0 .. 1 */
        float w = 0.5f + 0.5f * cosf(2.0f * (float)M_PI * (t * sp * 0.5f - d * 0.6f));
        float env = w * w * w;
        hsv2rgb(b + s * (0.25f + 0.5f * d), 0.9f, v * (0.08f + 0.92f * env), RGB(i));
    }
}

/* rain: drops land on random pixels, splash a little onto their
 * neighbours and fade; a dim cool floor between them */
static void fx_rain(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    float b, s; palette_range(p, &b, &s);
    float env[LED_COUNT], hue[LED_COUNT];
    for (int i = 0; i < LED_COUNT; i++) {
        float rate = 0.3f + 0.4f * hash1(i * 19);
        float ph = t * sp * rate + hash1(i * 5);
        int cyc = (int)floorf(ph);
        float f = ph - cyc;
        env[i] = hash1(i * 41 + cyc * 7) > 0.45f ? (f < 0.04f ? f / 0.04f : expf(-(f - 0.04f) * 5.0f)) : 0.0f;
        hue[i] = b + s * (0.35f + 0.3f * hash1(cyc * 11 + i));
    }
    for (int i = 0; i < LED_COUNT; i++) {
        float e = fminf(1.0f, env[i] + 0.25f * (env[(i + 1) % LED_COUNT] + env[(i + LED_COUNT - 1) % LED_COUNT]));
        hsv2rgb(hue[i], 0.8f - 0.4f * env[i], v * (0.06f + 0.94f * e), RGB(i));
    }
}

/* embers: a low red bed that glows up orange here and there, slower and
 * darker than fire */
static void fx_embers(const char *p, float t, float sp, float v, float o[LED_COUNT][3])
{
    (void)p;
    for (int i = 0; i < LED_COUNT; i++) {
        float n = vnoise(t * sp * 0.6f, i * 3 + 5), fl = vnoise(t * sp * 1.7f, i + 90);
        float heat = fminf(1.0f, 0.2f + 0.6f * n * n + 0.35f * fl * fl * fl * fl);
        hsv2rgb(2.0f + 26.0f * heat * heat, 1.0f - 0.25f * heat * heat * heat,
                v * (0.08f + 0.92f * powf(heat, 1.5f)), RGB(i));
    }
}

typedef struct {
    const char *name;
    effect_fn fn;
    bool pal;                     /* takes its colours from the palette */
} effect_def_t;

static const effect_def_t s_effects[] = {
    E("colorloop",  fx_colorloop,  true),
    E("rainbow",    fx_rainbow,    true),
    E("solid",      fx_solid,      true),
    E("breathe",    fx_breathe,    true),
    E("comet",      fx_comet,      true),
    E("chase",      fx_chase,      true),
    E("twinkle",    fx_twinkle,    true),
    E("lighthouse", fx_lighthouse, true),
    E("ripple",     fx_ripple,     true),
    E("ocean",      fx_ocean,      true),
    E("fire",       fx_fire,       false),
    E("candle",     fx_candle,     false),
    E("aurora",     fx_aurora,     false),
    E("plasma",     fx_plasma,     true),
    E("heartbeat",  fx_heartbeat,  true),
    E("flash",      fx_flash,      true),
    E("freqmatrix", fx_freqmatrix, true),
    E("spectrum",   fx_spectrum,   true),
    E("song",       fx_song,       true),
    E("sunrise",    fx_sunrise,    false),
    E("tide",       fx_tide,       true),
    E("meteor",     fx_meteor,     true),
    E("shimmer",    fx_shimmer,    true),
    E("spin",       fx_spin,       true),
    E("pulse",      fx_pulse,      true),
    E("rain",       fx_rain,       true),
    E("embers",     fx_embers,     false),
};

#define EFFECT_COUNT ((int)(sizeof(s_effects) / sizeof(s_effects[0])))

int led_fx_count(void)
{
    return EFFECT_COUNT;
}

const char *led_fx_name(int index)
{
    return index >= 0 && index < EFFECT_COUNT ? s_effects[index].name : "";
}

int led_fx_index(const char *name)
{
    for (int i = 0; i < EFFECT_COUNT; i++) {
        if (strcmp(name, s_effects[i].name) == 0) {
            return i;
        }
    }
    return -1;
}

bool led_fx_uses_palette(const char *mode)
{
    int i = led_fx_index(mode);
    return i < 0 || s_effects[i].pal;
}

void led_fx_render(const led_fx_in_t *in, const char *mode, const char *palette,
                   float t, float speed, float intensity, float px[LED_COUNT][3])
{
    s_in = in;
    int i = led_fx_index(mode);
    const effect_def_t *e = &s_effects[i >= 0 ? i : 0];
    /* custom: effects ask for ~0.9 saturation, scaled to land on the picked
     * one. Only for palette effects: fire, candle and co. keep their own. */
    s_sat_scale = 1.0f;
    if (e->pal && strcmp(palette, "custom") == 0) {
        float h, sat;
        custom_hs(&h, &sat);
        s_sat_scale = sat / 0.9f;
    }
    e->fn(palette, t, speed, intensity, px);
    s_sat_scale = 1.0f;
}

void led_fx_effective(const char *mode, const char *palette, bool quiet, bool preview,
                      const char **mode_out, const char **palette_out)
{
    /* quiet hours never cycle colours: rainbow and colorloop hold still in
     * the chosen palette (the full wheel: warm). This used to force warm for
     * every palette, so at night palette changes did nothing. */
    if (quiet && (strcmp(mode, "rainbow") == 0 || strcmp(mode, "colorloop") == 0)) {
        mode = "solid";
        if (strcmp(palette, "default") == 0) {
            palette = "warm";
        }
    }
    if (preview) {
        palette = "custom";       /* the colour picker, live */
    }
    *mode_out = mode;
    *palette_out = palette;
}

void led_fx_hsv(float h, float s, float v, float *r, float *g, float *b)
{
    hsv2rgb(h, s, v, r, g, b);
}

/* ---- output -------------------------------------------------------------- */

static uint8_t s_gamma[256];

void led_fx_gamma_init(void)
{
    /* WS2812 output is roughly linear in the PWM code, while perception is
     * non-linear. A full 2.2 exponent made the default intensity (128/255)
     * a 22% duty cycle: the ring looked dull and the reds dominated the
     * blues. 1.2 keeps the hue but stays visibly bright. */
    for (int i = 0; i < 256; i++) {
        float v = (float)i / 255.0f;
        s_gamma[i] = (uint8_t)(powf(v, 1.2f) * 255.0f + 0.5f);
    }
}

uint8_t led_fx_gamma(float v)
{
    v = fmaxf(0.0f, fminf(1.0f, v));      /* also catches NaN-free negatives */
    return s_gamma[(uint8_t)(v * 255.0f + 0.5f)];
}

/* Single output stage: current budget, then gamma. The budget is taken from
 * the post-gamma duty (what the LEDs actually draw): measured before gamma it
 * over-estimated the current and capped below led_max_ma. */
float led_fx_output(const float px[LED_COUNT][3], int max_ma, uint8_t out[LED_COUNT][3])
{
    float ma = 0;
    for (int i = 0; i < LED_COUNT; i++) {
        for (int c = 0; c < 3; c++) {
            ma += led_fx_gamma(px[i][c]) / 255.0f * LED_MA_PER_CHANNEL;
        }
    }
    float cap = (float)max_ma;
    /* gamma is v^1.2, so scaling the input by k scales the duty by k^1.2 */
    float scale = ma > cap ? powf(cap / ma, 1.0f / 1.2f) : 1.0f;
    float drawn = 0;
    for (int i = 0; i < LED_COUNT; i++) {
        for (int c = 0; c < 3; c++) {
            out[i][c] = led_fx_gamma(px[i][c] * scale);
            drawn += out[i][c] / 255.0f * LED_MA_PER_CHANNEL;
        }
    }
    return drawn;
}
