#pragma once

#include <stdbool.h>
#include "esp_http_server.h"
#include "esp_partition.h"
#include "lvgl.h"

/* Read-only wallpapers stored in the `wall` flash partition and rendered
 * straight from the memory-mapped region: no pixel buffer in RAM. Three fixed
 * slots hold 240x320 RGB565 images; the Android app can replace a slot over
 * HTTP without touching the others. */

#define WALLPAPER_SLOTS 3
#define WALLPAPER_W 240
#define WALLPAPER_H 320
#define WALLPAPER_PIXEL_SIZE (WALLPAPER_W * WALLPAPER_H * 2)
/* Slots must start on a flash sector boundary. 150 KB rounds up to 38 sectors. */
#define WALLPAPER_SLOT_SIZE 0x26000

void wallpaper_init(void);
int wallpaper_count(void);
bool wallpaper_present(int slot);
const char *wallpaper_name(int slot);
const lv_image_dsc_t *wallpaper_image(int slot);

/* Selection is kept in g_cfg.wallpaper_index; this only refreshes the LVGL
 * generation counter so the clock slide swaps the image live. */
void wallpaper_select(int slot);
uint32_t wallpaper_generation(void);
bool wallpaper_uploading(void);

/* raw=false: `[u16 preview_len][preview JPEG][240x320 baseline JPEG]`.
 * raw=true:  `[u16 preview_len][preview JPEG][153,600 B RGB565 LE]` (the phone
 * has already dithered it). has_crc: CRC32 (esp_crc32_le / zlib) of the pixel
 * bytes the phone sent; checked against a flash readback. Streams
 * request into one slot. Unmaps during the write, verifies the decoded CRC,
 * then updates the header and remaps. Returns true on success. */
bool wallpaper_upload(httpd_req_t *req, int slot, const char *name,
                      bool raw, bool has_crc, uint32_t want_crc);

/* true when the last wallpaper_upload() failed only for lack of RAM (retry) */
bool wallpaper_last_upload_busy(void);
