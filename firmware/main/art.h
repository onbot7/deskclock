#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"

/* Album art.
 *
 * The phone uploads a 200x200 baseline JPEG (Last.fm fallback: 64x64 PNG) to
 * LittleFS. The art task decodes it in MCU-row strips straight into the next
 * slot of a 12-slot ring in the `art` flash partition, then memory-maps that
 * slot: the sharp tile is drawn from flash with zero pixel RAM. The music
 * slide sits on the shared dimmed wallpaper (ui/backdrop.c), so no copy of
 * the art is kept in RAM. The newest valid slot is restored after reboot. */

#define ART_DIM      192            /* max tile edge; shown 1:1 on the music slide */

void art_init(void);

/* Called by the HTTP handler after the JPEG has been written to LittleFS. */
void art_saved(const char *art_id);
void art_clear(void);

/* Safe to call from the UI task only (inside the LVGL lock). */
const lv_image_dsc_t *art_dsc(void);      /* sharp tile, w/h <= ART_DIM */
bool art_available(void);
/* Main colours of the current cover (hue 0..360, saturation 0..1), most
 * prominent first; returns how many (0..3). For the "album" LED palette. */
int art_palette(float hue[3], float sat[3]);
uint32_t art_generation(void);

const char *art_id(void);          /* art currently on screen */
const char *art_pending_id(void);  /* last upload, possibly still decoding */
