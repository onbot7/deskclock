#pragma once

/* LEDC PWM on CONFIG_DESKCLOCK_BL_GPIO -> module LED pin -> S8050 -> backlight.
 * Starts dark so the panel's power-on garbage is never visible. */
void backlight_init(void);
/* 0..100 %, faded over fade_ms. */
void backlight_set(int percent, int fade_ms);
int  backlight_get(void);
