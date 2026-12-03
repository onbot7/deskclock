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
