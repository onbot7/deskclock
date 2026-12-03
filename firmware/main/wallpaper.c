#include "esp_heap_caps.h"
#include <stdlib.h>
#include "wallpaper.h"

#include <stdio.h>
#include "util/recv.h"
#include <string.h>
#include "esp_crc.h"
#include "esp_err.h"
#include "esp_log.h"
#include "tjpgd/tjpgd.h"

static const char *TAG = "wallpaper";

/* Header written by tools/wallpaper.py (v2). Sector 0: 'WALL', u16 version,
 * u16 count, u32 data_base, u32 reserved; then 3 x 64-byte entries:
 * u16 id, u16 w, u16 h, u16 format, u32 offset, u32 size, u32 crc, name[44].
 * Pixel slots start at 0x1000, each exactly 150 KB. */
#define WALL_HDR_SECTOR 0x1000
#define WALL_SLOT_BASE 0x1000
#define WALL_ENTRY_SIZE 64
#define WALL_FMT_RGB565 1
#define WALL_POOL 4096

static bool s_last_upload_busy;     /* last upload refused: no RAM for its buffers */

typedef struct {
    uint16_t w, h, fmt;
    uint32_t offset, size, crc;
    char name[32];
    lv_image_dsc_t dsc;
    bool present;
} wall_slot_t;

typedef struct {
    const esp_partition_t *part;
    const uint8_t *map;
    esp_partition_mmap_handle_t handle;
    wall_slot_t slot[WALLPAPER_SLOTS];
    uint32_t generation;
    bool uploading;
    int upload_slot;
} wall_ctx_t;

static wall_ctx_t s_ctx;

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void wr16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void wr32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static void parse(const uint8_t *b)
{
    for (int i = 0; i < WALLPAPER_SLOTS; i++) {
        wall_slot_t *s = &s_ctx.slot[i];
        const uint8_t *e = b + 16 + i * WALL_ENTRY_SIZE;
        s->w = rd16(e + 2);
        s->h = rd16(e + 4);
        s->fmt = rd16(e + 6);
        s->offset = rd32(e + 8);
        s->size = rd32(e + 12);
        s->crc = rd32(e + 16);
        memcpy(s->name, e + 20, sizeof(s->name) - 1);
        s->name[sizeof(s->name) - 1] = '\0';
        s->present = false;
        memset(&s->dsc, 0, sizeof(s->dsc));
        if (s->fmt != WALL_FMT_RGB565 || s->w != WALLPAPER_W ||
            s->h != WALLPAPER_H || s->size != WALLPAPER_PIXEL_SIZE ||
            s->offset != WALL_SLOT_BASE + i * WALLPAPER_SLOT_SIZE ||
            !s_ctx.map) {
            continue;
        }
        const uint8_t *px = s_ctx.map + s->offset;
        if (esp_crc32_le(0, (uint8_t *)px, WALLPAPER_PIXEL_SIZE) != s->crc) {
            ESP_LOGW(TAG, "slot %d crc mismatch - ignored", i);
            continue;
        }
        s->present = true;
        s->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
        s->dsc.header.cf = LV_COLOR_FORMAT_RGB565;
        s->dsc.header.flags = 0;
        s->dsc.header.w = s->w;
        s->dsc.header.h = s->h;
        s->dsc.header.stride = s->w * 2;
        s->dsc.data = (void *)px;
        s->dsc.data_size = s->size;
    }
    s_ctx.generation++;
}

static bool map_partition(void)
{
    const void *ptr = NULL;
    esp_err_t err = esp_partition_mmap(s_ctx.part, 0, s_ctx.part->size,
                                       ESP_PARTITION_MMAP_DATA, &ptr, &s_ctx.handle);
    if (err != ESP_OK || !ptr) {
        ESP_LOGE(TAG, "mmap failed: %s", esp_err_to_name(err));
        return false;
    }
    s_ctx.map = (const uint8_t *)ptr;
    return true;
}

void wallpaper_init(void)
{
    s_ctx.part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, 0x40, "wall");
    if (!s_ctx.part) {
        ESP_LOGW(TAG, "no wall partition - using gradient");
        return;
    }
    if (!map_partition()) {
        return;
    }
    const uint8_t *b = s_ctx.map;
    if (b[0] != 'W' || b[1] != 'A' || b[2] != 'L' || b[3] != 'L' || rd16(b + 4) < 2) {
        ESP_LOGW(TAG, "no v2 wallpaper header - using gradient");
        return;
    }
    parse(b);
    int n = 0;
    for (int i = 0; i < WALLPAPER_SLOTS; i++) {
        n += s_ctx.slot[i].present ? 1 : 0;
    }
    ESP_LOGI(TAG, "%d/%d wallpaper(s) in flash", n, WALLPAPER_SLOTS);
}

int wallpaper_count(void)
{
    return WALLPAPER_SLOTS;
}

bool wallpaper_present(int slot)
{
    return slot >= 0 && slot < WALLPAPER_SLOTS && s_ctx.slot[slot].present;
}

const char *wallpaper_name(int slot)
{
    if (slot < 0 || slot >= WALLPAPER_SLOTS) {
        return "";
    }
    return s_ctx.slot[slot].present ? s_ctx.slot[slot].name : "";
}

const lv_image_dsc_t *wallpaper_image(int slot)
{
    if (slot < 0 || slot >= WALLPAPER_SLOTS) {
        return NULL;
    }
    return &s_ctx.slot[slot].dsc;
}

void wallpaper_select(int slot)
{
    (void)slot;             /* the index itself lives in g_cfg */
    s_ctx.generation++;
}

uint32_t wallpaper_generation(void)
{
    return s_ctx.generation;
}

bool wallpaper_uploading(void)
{
    return s_ctx.uploading;
}

/* ---- HTTP upload --------------------------------------------------------- */

typedef struct {
    httpd_req_t *req;
    size_t remaining;
    bool error;
    FILE *src_file;             /* also tee the JPEG into LittleFS */
} upload_src_t;

static size_t upload_input(JDEC *jd, uint8_t *buff, size_t n)
{
    upload_src_t *src = (upload_src_t *)jd->device;
    if (src->error || n == 0) {
        return 0;
    }
    /* TJPGD reads ahead in fixed chunks; a short tail is normal at EOI. */
    if (n > src->remaining) {
        n = src->remaining;
    }
    if (n == 0) {
        return 0;
    }
    size_t got = 0;
    uint8_t scratch[256];
    while (got < n) {
        size_t want = n - got;
        uint8_t *dst = buff ? buff + got : scratch;
        if (!buff && want > sizeof(scratch)) {
            want = sizeof(scratch);
        }
        int r = recv_bounded(src->req, (char *)dst, want);
        if (r <= 0) {
            src->error = true;
            return got;
        }
        got += (size_t)r;
        if (!buff && src->src_file) {
            fwrite(scratch, 1, (size_t)r, src->src_file);
        }
    }
    if (buff && src->src_file) {
        fwrite(buff, 1, got, src->src_file);
    }
    src->remaining -= got;
    return got;
}

static uint32_t s_upload_crc;

static int upload_output(JDEC *jd, void *bitmap, JRECT *rect)
{
    (void)jd;
    const uint8_t *src = (const uint8_t *)bitmap;
    int w = rect->right - rect->left + 1;
    uint32_t base = WALL_SLOT_BASE + (uint32_t)s_ctx.upload_slot * WALLPAPER_SLOT_SIZE;
    for (int y = rect->top; y <= rect->bottom; y++) {
        size_t row = (size_t)w * 2;
        uint32_t off = base + (uint32_t)y * WALLPAPER_W * 2 +
                       (uint32_t)rect->left * 2;
        if (esp_partition_write(s_ctx.part, off, src, row) != ESP_OK) {
            return 0;
        }
        src += row;
    }
    return 1;
}

bool wallpaper_upload(httpd_req_t *req, int slot, const char *name,
                      bool raw, bool has_crc, uint32_t want_crc)
{
    if (!s_ctx.part || slot < 0 || slot >= WALLPAPER_SLOTS) {
        return false;
    }
    /* Work buffers (12 KB) live only for the upload: header sector, TJPGD
     * pool / flash write pool, preview chunk. Too big for the 8 KB HTTP
     * stack, and keeping them static cost 12 KB of RAM forever. */
    uint8_t *work = heap_caps_malloc(WALL_HDR_SECTOR + WALL_POOL + WALL_POOL,
                                     MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!work) {
        s_last_upload_busy = true;
        return false;
    }
    s_last_upload_busy = false;
    s_ctx.uploading = true;
    /* Hide the old image before its mapping goes away. */
    for (int i = 0; i < WALLPAPER_SLOTS; i++) {
        s_ctx.slot[i].dsc.data = NULL;
    }
    s_ctx.generation++;

    bool ok = false;
    bool unmapped = false;
    uint8_t *header = work;
    uint8_t *pool = work + WALL_HDR_SECTOR;
    uint8_t *preview = pool + WALL_POOL;
    size_t preview_len = 0;

    if (esp_partition_read(s_ctx.part, 0, header, WALL_HDR_SECTOR) != ESP_OK) {
        ESP_LOGE(TAG, "header read failed");
        goto out;
    }
    /* Framing: u16 little-endian preview length, preview bytes, JPEG bytes. */
    int r = recv_bounded(req, (char *)preview, 2);
    if (r != 2) {
        ESP_LOGW(TAG, "short framing header");
        goto out;
    }
    preview_len = (size_t)(uint8_t)preview[0] | ((size_t)(uint8_t)preview[1] << 8);
    if (preview_len == 0 || preview_len > 4096 ||
        preview_len + 2 >= req->content_len) {
        ESP_LOGW(TAG, "bad preview length %u", (unsigned)preview_len);
        goto out;
    }
    char preview_path[40];
    snprintf(preview_path, sizeof(preview_path), "/littlefs/wall_preview_%d.jpg", slot);
    FILE *pf = fopen(preview_path, "wb");
    if (!pf) {
        ESP_LOGE(TAG, "cannot write preview");
        goto out;
    }
    size_t got = 0;
    while (got < preview_len) {
        r = recv_bounded(req, (char *)preview, preview_len - got);
        if (r <= 0) break;
        if (fwrite(preview, 1, (size_t)r, pf) != (size_t)r) break;
        got += (size_t)r;
    }
    bool preview_ok = got == preview_len;
    fclose(pf);
    if (!preview_ok) {
        ESP_LOGW(TAG, "short preview");
        remove(preview_path);
        goto out;
    }

    esp_partition_munmap(s_ctx.handle);
    s_ctx.handle = 0;
    s_ctx.map = NULL;
    unmapped = true;

    uint32_t base = WALL_SLOT_BASE + (uint32_t)slot * WALLPAPER_SLOT_SIZE;
    if (esp_partition_erase_range(s_ctx.part, base, WALLPAPER_SLOT_SIZE) != ESP_OK) {
        ESP_LOGE(TAG, "erase slot %d failed", slot);
        goto out;
    }

    char source_path[40];
    snprintf(source_path, sizeof(source_path), "/littlefs/wall_src_%d.jpg", slot);

    if (raw) {
        /* Phone-dithered RGB565 (little-endian, row-major): no JPEG artefacts,
         * no on-device decode. Stream 4 KB chunks straight into the slot. */
        remove(source_path);    /* the phone keeps the original */
        if (req->content_len - 2 - preview_len != WALLPAPER_PIXEL_SIZE) {
            ESP_LOGW(TAG, "raw body is %u B, want %u",
                     (unsigned)(req->content_len - 2 - preview_len), WALLPAPER_PIXEL_SIZE);
            goto out;
        }
        uint32_t off = 0;
        while (off < WALLPAPER_PIXEL_SIZE) {
            size_t want = WALLPAPER_PIXEL_SIZE - off;
            if (want > WALL_POOL) want = WALL_POOL;
            size_t have = 0;
            while (have < want) {
                r = recv_bounded(req, (char *)pool + have, want - have);
                if (r <= 0) {
                    ESP_LOGW(TAG, "raw body cut at %u", (unsigned)(off + have));
                    goto out;
                }
                have += (size_t)r;
            }
            if (esp_partition_write(s_ctx.part, base + off, pool, have) != ESP_OK) {
                ESP_LOGE(TAG, "flash write failed at %u", (unsigned)off);
                goto out;
            }
            off += have;
        }
        goto verify;
    }

    FILE *sf = fopen(source_path, "wb");
    if (!sf) {
        ESP_LOGE(TAG, "cannot store source JPEG");
        goto out;
    }
    upload_src_t src = {
        .req = req, .remaining = req->content_len - 2 - preview_len, .src_file = sf,
    };
    s_ctx.upload_slot = slot;
    s_upload_crc = 0;
    JDEC jd;
    JRESULT rc = jd_prepare(&jd, upload_input, pool, WALL_POOL, &src);
    if (rc != JDR_OK || src.error) {
        ESP_LOGW(TAG, "jd_prepare %d", rc);
        fclose(sf);
        remove(source_path);
        goto out;
    }
    if (jd.width != WALLPAPER_W || jd.height != WALLPAPER_H) {
        ESP_LOGW(TAG, "unexpected size %ux%u", jd.width, jd.height);
        fclose(sf);
        remove(source_path);
        goto out;
    }
    rc = jd_decomp(&jd, upload_output, 0);
    fclose(sf);
    if (rc != JDR_OK || src.error) {
        ESP_LOGW(TAG, "jd_decomp %d", rc);
        remove(source_path);
        goto out;
    }

verify:
    /* CRC in linear flash order (TJPGD emits MCU blocks out of line order). */
    s_upload_crc = 0;
    for (uint32_t off = 0; off < WALLPAPER_PIXEL_SIZE; off += WALL_HDR_SECTOR) {
        uint32_t chunk = WALLPAPER_PIXEL_SIZE - off;
        if (chunk > WALL_HDR_SECTOR) {
            chunk = WALL_HDR_SECTOR;
        }
        if (esp_partition_read(s_ctx.part, base + off, header, chunk) != ESP_OK) {
            ESP_LOGE(TAG, "pixel readback failed");
            goto out;
        }
        s_upload_crc = esp_crc32_le(s_upload_crc, header, chunk);
    }

    if (has_crc && s_upload_crc != want_crc) {
        ESP_LOGW(TAG, "CRC mismatch: flash %08lx, phone %08lx",
                 (unsigned long)s_upload_crc, (unsigned long)want_crc);
        goto out;
    }

    /* Publish the slot only after the pixels and their CRC are on flash. */
    if (esp_partition_read(s_ctx.part, 0, header, WALL_HDR_SECTOR) != ESP_OK) {
        ESP_LOGE(TAG, "header re-read failed");
        goto out;
    }
    if (header[0] != 'W' || header[1] != 'A' || header[2] != 'L' || header[3] != 'L' ||
        rd16(header + 4) < 2) {
        /* blank partition (a new clock): start the v2 header that
         * tools/wallpaper.py would have written, all slots empty, or the
         * upload vanishes on the next boot */
        memset(header, 0xFF, WALL_HDR_SECTOR);
        memcpy(header, "WALL", 4);
        wr16(header + 4, 2);
        wr16(header + 6, WALLPAPER_SLOTS);
        wr32(header + 8, 16 + WALLPAPER_SLOTS * WALL_ENTRY_SIZE);
        wr32(header + 12, 0);
        for (int i = 0; i < WALLPAPER_SLOTS; i++) {
            uint8_t *x = header + 16 + i * WALL_ENTRY_SIZE;
            memset(x, 0, WALL_ENTRY_SIZE);
            wr16(x, (uint16_t)(i + 1));
            wr32(x + 8, WALL_SLOT_BASE + (uint32_t)i * WALLPAPER_SLOT_SIZE);
        }
        ESP_LOGW(TAG, "blank wallpaper partition: new header");
    }
    uint8_t *e = header + 16 + slot * WALL_ENTRY_SIZE;
    wr16(e, (uint16_t)(slot + 1));
    wr16(e + 2, WALLPAPER_W);
    wr16(e + 4, WALLPAPER_H);
    wr16(e + 6, WALL_FMT_RGB565);
    wr32(e + 8, base);
    wr32(e + 12, WALLPAPER_PIXEL_SIZE);
    wr32(e + 16, s_upload_crc);
    memset(e + 20, 0, 44);
    snprintf((char *)e + 20, 44, "%s", name ? name : "Photo");
    if (esp_partition_erase_range(s_ctx.part, 0, WALL_HDR_SECTOR) != ESP_OK ||
        esp_partition_write(s_ctx.part, 0, header, WALL_HDR_SECTOR) != ESP_OK) {
        ESP_LOGE(TAG, "header update failed");
        goto out;
    }
    ok = true;
    ESP_LOGI(TAG, "slot %d written: %ux%u crc=%08x '%s'", slot,
             WALLPAPER_W, WALLPAPER_H, s_upload_crc, (char *)e + 20);

out:
    if (unmapped) {
        if (!map_partition()) {
            s_ctx.map = NULL;
        }
    }
    if (s_ctx.map) {
        parse(s_ctx.map);
    }
    s_ctx.uploading = false;
    s_ctx.generation++;
    free(work);
    return ok;
}

bool wallpaper_last_upload_busy(void)
{
    return s_last_upload_busy;
}
