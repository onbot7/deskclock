#pragma once
#include <stdbool.h>

void ui_init(void);
void ui_art_updated(void);
/* Replay the boot screen + LED boot flavour (app preview). Any task. */
void ui_request_boot_preview(void);
/* Foil pad: tap = next slide (or dismiss alert), hold = pin/unpin. Any task. */
void ui_touch_tap(void);
void ui_touch_hold(void);
void ui_touch_long_hold(void);   /* 3 s: show the pairing code */
void ui_show_pairing(bool on);   /* also used at first setup */
/* Showcase tour (POST /cmd {"showcase":true|false}). Any task. */
void ui_showcase(bool on);
bool ui_showcase_active(void);
bool ui_lyrics_view(void);
/* User boot logo (POST /boot/logo, boot_icon "logo") */
#define BOOT_LOGO_PATH "/littlefs/logo.t4"
#define BOOT_LOGO_MAX (8 * 1024)          /* music slide held: phone sends lyric lines */
