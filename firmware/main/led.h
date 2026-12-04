#pragma once

#include <stdbool.h>
#include <stdint.h>

void led_init(void);
void led_start_task(void);

/* Effect catalogue shared with the HTTP API (/effects) and the Android app. */
int led_effect_count(void);
const char *led_effect_name(int index);
bool led_effect_valid(const char *name);
bool led_effect_in_case(const char *name);

/* Temporary image override (PixelForge): 7 RGB triples, valid for a duration. */
void led_set_pixels(const uint8_t *rgb21, uint32_t duration_ms);

/* Colour-picker preview: for ~10 s after the last call the ring uses rgb
 * (0xRRGGBB) as the "custom" palette colour, then returns to the config.
 * RAM only; the app persists the final pick through /config. */
void led_preview_color(int rgb);
/* End the preview now (a saved LED change, led_reset). */
void led_preview_cancel(void);

/* The last frame sent to the strip (GET /led/state). */
typedef struct {
    char mode[16];          /* what ran: the effect, or boot/alert/provision/offline/pixels */
    char palette[16];       /* the palette the effect used */
    bool preview;           /* colour-picker preview live */
    bool quiet;             /* quiet hours (intensity 15 %) */
    float ma;               /* estimated draw after the cap */
    uint8_t px[7][3];       /* RGB bytes after gamma and the cap */
} led_state_t;
void led_state_get(led_state_t *out);

/* Boot animation (accelerating accent chase). Takes priority over everything. */
void led_set_boot_anim(bool on);

/* Temporary effect override (showcase): mode name, or NULL to return to the
 * saved config. Never written to NVS. */
void led_override(const char *mode);

/* Boot animation flavours (config "boot_led"): comet, bloom, spectrum, pulse,
 * orbit, ignite, off. */
int led_boot_mode_count(void);
const char *led_boot_mode_name(int index);
bool led_boot_mode_valid(const char *name);
