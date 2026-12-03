#include "art.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "esp_crc.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_partition.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_heap_caps.h"
#include "esp_littlefs.h"
#include "app_state.h"
#include "pngdec.h"
#include "tjpgd/tjpgd.h"

static const char *TAG = "art";
static const char *ART_PATH = "/littlefs/art.jpg";

#define PNG_MAX_RAW   (40 * 1024)   /* Last.fm 64s PNG is 16,448 B of scanlines */
#define PNG_MAX_DIM   64
#define SLOT_SIZE     0x13000       /* 76 KB = 19 sectors: 32 B header + 192*192*2; 7 slots in 576 KB */
#define HDR_SIZE      32
#define ART_MAGIC     0x31545241u   /* "ART1" */
#define STRIP_ROWS    16            /* tallest TJPGD MCU (4:2:0) */

typedef struct {
    uint32_t magic;
    uint32_t seq;
    uint16_t w, h;
    uint32_t crc;                   /* CRC32 of w*h*2 pixel bytes */
    char     id[16];                /* raw, not NUL-terminated */
} art_hdr_t;
_Static_assert(sizeof(art_hdr_t) == HDR_SIZE, "art header size");

static const esp_partition_t *s_part;
static int s_slots;
static int s_next_slot;
static uint32_t s_seq;

/* current + previous mapping; the one two generations old is unmapped */
static esp_partition_mmap_handle_t s_map_cur, s_map_prev;
static bool s_have_cur, s_have_prev;

static const uint16_t *s_px;        /* front tile pixels (in flash) */
static int s_w, s_h;
static uint32_t s_gen;
static bool s_ready;
static char s_art_id[ART_ID_LEN];      /* id of the art on screen */
static char s_pending_id[ART_ID_LEN];  /* id of the upload being decoded */
static SemaphoreHandle_t s_sem;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;

static lv_image_dsc_t s_dsc;

/* decode-time state */
static int s_slot;                  /* slot being written */
static int s_dec_w;
static uint16_t *s_strip;           /* STRIP_ROWS * s_dec_w, heap, decode only */
static bool s_write_err;

static void art_task(void *arg);
static void album_palette(const uint16_t *px, int w, int h);

/* ---- small helpers -------------------------------------------------------- */

static inline uint8_t expand5(uint16_t v) { return (uint8_t)((v << 3) | (v >> 2)); }
static inline uint8_t expand6(uint16_t v) { return (uint8_t)((v << 2) | (v >> 4)); }

static size_t slot_off(int slot)
{
    return (size_t)slot * SLOT_SIZE;
}


/* Map `slot`, verify its CRC, build the background and flip everything to
 * the front. On failure the previous art stays on screen. */
static bool publish_slot(int slot, const art_hdr_t *hdr)
{
    esp_partition_mmap_handle_t h;
    const void *ptr;
    esp_err_t err = esp_partition_mmap(s_part, slot_off(slot), SLOT_SIZE,
                                       ESP_PARTITION_MMAP_DATA, &ptr, &h);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "mmap slot %d: %s", slot, esp_err_to_name(err));
        return false;
    }
    const uint16_t *px = (const uint16_t *)((const uint8_t *)ptr + HDR_SIZE);
    size_t bytes = (size_t)hdr->w * hdr->h * 2;
    if (esp_crc32_le(0, (const uint8_t *)px, bytes) != hdr->crc) {
        ESP_LOGW(TAG, "slot %d CRC mismatch", slot);
        esp_partition_munmap(h);
        return false;
    }

    album_palette(px, hdr->w, hdr->h);
    taskENTER_CRITICAL(&s_lock);
    s_px = px;
    s_w = hdr->w;
    s_h = hdr->h;
    s_ready = true;
    s_gen++;
    taskEXIT_CRITICAL(&s_lock);

    if (s_have_prev) {
        esp_partition_munmap(s_map_prev);
    }
    s_map_prev = s_map_cur;
    s_have_prev = s_have_cur;
    s_map_cur = h;
    s_have_cur = true;
    return true;
}

/* ---- album palette ------------------------------------------------------- */
/* Main colours of the cover for the "album" LED palette: sample the tile,
 * bucket pixels by hue (24 bins) weighted by how colourful and bright they
 * are, take the 3 strongest bins with their average saturation. Grey covers
 * yield fewer colours (0 = none). */
static float s_pal_h[3], s_pal_s[3];
static int s_pal_n;
static portMUX_TYPE s_pal_lock = portMUX_INITIALIZER_UNLOCKED;

static void album_palette(const uint16_t *px, int w, int h)
{
    float wsum[24] = {0}, ssum[24] = {0}, hx[24] = {0}, hy[24] = {0};
    for (int y = 0; y < h; y += 3) {
        for (int x = 0; x < w; x += 3) {
            uint16_t c = px[y * w + x];
            float r = ((c >> 11) & 0x1F) / 31.0f, g = ((c >> 5) & 0x3F) / 63.0f, b = (c & 0x1F) / 31.0f;
            float mx = fmaxf(r, fmaxf(g, b)), mn = fminf(r, fminf(g, b)), d = mx - mn;
            if (mx < 0.15f || d < 0.12f) {
                continue;                                   /* black, grey, white */
            }
            float hue;
            if (mx == r) hue = 60.0f * fmodf((g - b) / d, 6.0f);
            else if (mx == g) hue = 60.0f * ((b - r) / d + 2.0f);
            else hue = 60.0f * ((r - g) / d + 4.0f);
            if (hue < 0) hue += 360.0f;
            float sat = d / mx, wt = sat * mx;
            int bin = (int)(hue / 15.0f) % 24;
            wsum[bin] += wt;
            ssum[bin] += sat * wt;
            hx[bin] += cosf(hue * (float)M_PI / 180.0f) * wt;
            hy[bin] += sinf(hue * (float)M_PI / 180.0f) * wt;
        }
    }
    float ph[3], ps[3];
    int n = 0;
    float total = 0;
    for (int i = 0; i < 24; i++) total += wsum[i];
    for (int k = 0; k < 3; k++) {
        int best = -1;
        for (int i = 0; i < 24; i++) {
            if (wsum[i] > 0 && (best < 0 || wsum[i] > wsum[best])) best = i;
        }
        if (best < 0 || wsum[best] < total * 0.06f) break;
        float hue = atan2f(hy[best], hx[best]) * 180.0f / (float)M_PI;
        ph[n] = hue < 0 ? hue + 360.0f : hue;
        ps[n] = fminf(1.0f, ssum[best] / wsum[best] * 1.15f);
        n++;
        for (int j = -1; j <= 1; j++) wsum[(best + j + 24) % 24] = 0;   /* next pick: a different colour */
    }
    taskENTER_CRITICAL(&s_pal_lock);
    for (int i = 0; i < n; i++) { s_pal_h[i] = ph[i]; s_pal_s[i] = ps[i]; }
    s_pal_n = n;
    taskEXIT_CRITICAL(&s_pal_lock);
}

int art_palette(float hue[3], float sat[3])
{
    taskENTER_CRITICAL(&s_pal_lock);
    int n = s_pal_n;
    for (int i = 0; i < n; i++) { hue[i] = s_pal_h[i]; sat[i] = s_pal_s[i]; }
    taskEXIT_CRITICAL(&s_pal_lock);
    return n;
}

/* ---- public --------------------------------------------------------------- */

void art_init(void)
{
    esp_vfs_littlefs_conf_t conf = {
        .base_path = "/littlefs",
        .partition_label = "littlefs",
        .format_if_mount_failed = true,
        .dont_mount = false,
    };
    esp_err_t err = esp_vfs_littlefs_register(&conf);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "littlefs mount failed: %s", esp_err_to_name(err));
    } else {
        size_t total = 0, used = 0;
        esp_littlefs_info(conf.partition_label, &total, &used);
        ESP_LOGI(TAG, "littlefs %.0f KB total, %.0f KB used",
                 total / 1024.0, used / 1024.0);
    }

    s_sem = xSemaphoreCreateBinary();
    memset(&s_dsc, 0, sizeof(s_dsc));

    s_part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, 0x41, "art");
    if (!s_part) {
        ESP_LOGE(TAG, "no `art` partition; album art disabled");
    } else {
        s_slots = (int)(s_part->size / SLOT_SIZE);
        /* restore the newest valid slot */
        int best = -1;
        art_hdr_t best_hdr = {0};
        for (int i = 0; i < s_slots; i++) {
            art_hdr_t hdr;
            if (esp_partition_read(s_part, slot_off(i), &hdr, sizeof(hdr)) != ESP_OK) {
                continue;
            }
            if (hdr.magic != ART_MAGIC || hdr.w == 0 || hdr.h == 0 ||
                hdr.w > ART_DIM || hdr.h > ART_DIM) {
                continue;
            }
            if (best < 0 || hdr.seq > best_hdr.seq) {
                best = i;
                best_hdr = hdr;
            }
        }
        if (best >= 0) {
            s_seq = best_hdr.seq;
            s_next_slot = (best + 1) % s_slots;
            if (publish_slot(best, &best_hdr)) {
                memset(s_art_id, 0, sizeof(s_art_id));
                memcpy(s_art_id, best_hdr.id, sizeof(best_hdr.id));
                ESP_LOGI(TAG, "restored art slot %d (%dx%d, seq %lu)", best,
                         best_hdr.w, best_hdr.h, (unsigned long)best_hdr.seq);
            }
        }
        ESP_LOGI(TAG, "%d art slots of %d KB", s_slots, SLOT_SIZE / 1024);
    }

    xTaskCreatePinnedToCore(art_task, "art", 4096, NULL, 2, NULL, 1);
}

const char *art_id(void) { return s_art_id; }
const char *art_pending_id(void) { return s_pending_id; }
bool art_available(void) { return s_ready; }
uint32_t art_generation(void) { return s_gen; }

const lv_image_dsc_t *art_dsc(void)
{
    taskENTER_CRITICAL(&s_lock);
    bool ready = s_ready;
    int w = s_w, h = s_h;
    const uint16_t *data = s_px;
    taskEXIT_CRITICAL(&s_lock);
    if (!ready) {
        return NULL;
    }
    s_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    s_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    s_dsc.header.w = w;
    s_dsc.header.h = h;
    s_dsc.header.stride = w * 2;
    s_dsc.data_size = (uint32_t)(w * h * 2);
    s_dsc.data = (const uint8_t *)data;
    return &s_dsc;
}


/* ---- decode into flash ---------------------------------------------------- */

static size_t infunc(JDEC *jd, uint8_t *buff, size_t n)
{
    FILE *f = (FILE *)jd->device;
    if (buff) {
        return fread(buff, 1, n, f);
    }
    fseek(f, (long)n, SEEK_CUR);
    return n;
}

/* TJPGD emits MCUs left to right, one MCU row at a time. Collect a full MCU
 * row in the strip, then write it to flash in one sequential write. */
static int outfunc(JDEC *jd, void *bitmap, JRECT *rect)
{
    (void)jd;
    const uint16_t *src = (const uint16_t *)bitmap;
    int w = rect->right - rect->left + 1;
    int rows = rect->bottom - rect->top + 1;
    for (int y = 0; y < rows; y++) {
        memcpy(&s_strip[y * s_dec_w + rect->left], &src[y * w], (size_t)w * 2);
    }
    if (rect->right == s_dec_w - 1) {
        size_t off = slot_off(s_slot) + HDR_SIZE + (size_t)rect->top * s_dec_w * 2;
        if (esp_partition_write(s_part, off, s_strip, (size_t)rows * s_dec_w * 2) != ESP_OK) {
            s_write_err = true;
            return 0;
        }
    }
    return 1;
}

static bool prepare_slot(void)
{
    /* Ring of 7: the next slot is never the one on screen or the previous
     * one still mapped. */
    s_slot = s_next_slot;
    esp_err_t err = esp_partition_erase_range(s_part, slot_off(s_slot), SLOT_SIZE);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "erase slot %d: %s", s_slot, esp_err_to_name(err));
        return false;
    }
    s_write_err = false;
    return true;
}

static void commit(int w, int h, const char *kind, int64_t t0)
{
    art_hdr_t hdr = {
        .magic = ART_MAGIC,
        .seq = s_seq + 1,
        .w = (uint16_t)w,
        .h = (uint16_t)h,
    };
    /* fixed 16-byte field, may be unterminated */
    memcpy(hdr.id, s_pending_id, strnlen(s_pending_id, sizeof(hdr.id)));

    /* CRC from flash readback, through a temporary mapping */
    esp_partition_mmap_handle_t mh;
    const void *ptr;
    if (esp_partition_mmap(s_part, slot_off(s_slot), SLOT_SIZE, ESP_PARTITION_MMAP_DATA,
                           &ptr, &mh) != ESP_OK) {
        ESP_LOGE(TAG, "mmap for CRC failed");
        return;
    }
    hdr.crc = esp_crc32_le(0, (const uint8_t *)ptr + HDR_SIZE, (size_t)w * h * 2);
    esp_partition_munmap(mh);

    /* header last: a power cut mid-decode leaves an erased (invalid) slot */
    if (esp_partition_write(s_part, slot_off(s_slot), &hdr, sizeof(hdr)) != ESP_OK) {
        ESP_LOGE(TAG, "header write failed");
        return;
    }
    s_seq = hdr.seq;
    s_next_slot = (s_slot + 1) % s_slots;
    if (publish_slot(s_slot, &hdr)) {
        memcpy(s_art_id, s_pending_id, sizeof(s_art_id));
        ESP_LOGI(TAG, "%s art %dx%d -> slot %d in %lld ms, stack free %u",
                 kind, w, h, s_slot, (long long)((esp_timer_get_time() - t0) / 1000),
                 (unsigned)uxTaskGetStackHighWaterMark(NULL));
    }
}

/* Raw upload from the app: "R565", u16 width, u16 height (little-endian),
 * then RGB565 LE pixels already resized and dithered on the phone. Copied
 * into the slot as is: no decoder, no JPEG artefacts. */
static void decode_raw(FILE *f, int64_t t0)
{
    uint8_t hd[8];
    if (fread(hd, 1, sizeof(hd), f) != sizeof(hd)) {
        return;
    }
    int w = hd[4] | (hd[5] << 8), h = hd[6] | (hd[7] << 8);
    if (w < 8 || h < 8 || w > ART_DIM || h > ART_DIM) {
        ESP_LOGW(TAG, "raw art %dx%d rejected", w, h);
        return;
    }
    if (!prepare_slot()) {
        return;
    }
    static uint8_t chunk[2048];
    size_t want = (size_t)w * h * 2, done = 0;
    while (done < want) {
        size_t n = want - done < sizeof(chunk) ? want - done : sizeof(chunk);
        if (fread(chunk, 1, n, f) != n ||
            esp_partition_write(s_part, slot_off(s_slot) + HDR_SIZE + done, chunk, n) != ESP_OK) {
            ESP_LOGW(TAG, "raw art short or write failed at %u", (unsigned)done);
            return;
        }
        done += n;
    }
    commit(w, h, "RAW", t0);
}

/* Last.fm fallback art is a 64x64 PNG. Decode it into a transient heap
 * buffer and copy it into the slot (8 KB for the duration of the decode). */
static void decode_png(FILE *f, int64_t t0)
{
    uint16_t *buf = heap_caps_malloc(PNG_MAX_DIM * PNG_MAX_DIM * 2, MALLOC_CAP_8BIT);
    if (!buf) {
        ESP_LOGW(TAG, "PNG: no memory");
        return;
    }
    pngdec_info_t pi;
    pngdec_err_t err = pngdec_decode(f, buf, PNG_MAX_DIM, PNG_MAX_RAW, &pi);
    if (err == PNGDEC_OK && (pi.out_w < 8 || pi.out_h < 8)) {
        err = PNGDEC_ERR_UNSUPPORTED;
    }
    if (err != PNGDEC_OK) {
        ESP_LOGW(TAG, "PNG %s: %lux%lu", pngdec_strerror(err),
                 (unsigned long)pi.src_w, (unsigned long)pi.src_h);
        free(buf);
        return;
    }
    if (prepare_slot() &&
        esp_partition_write(s_part, slot_off(s_slot) + HDR_SIZE, buf,
                            (size_t)pi.out_w * pi.out_h * 2) == ESP_OK) {
        free(buf);
        commit(pi.out_w, pi.out_h, "PNG", t0);
        return;
    }
    free(buf);
}

#define JPEG_POOL 4096

static void decode_jpeg_in(FILE *f, int64_t t0, uint8_t *pool)
{
    JDEC jd;
    JRESULT rc = jd_prepare(&jd, infunc, pool, JPEG_POOL, f);
    if (rc != JDR_OK) {
        ESP_LOGW(TAG, "jd_prepare %d", rc);
        return;
    }
    int scale = 0;
    while (scale < 3 && ((jd.width >> scale) > ART_DIM || (jd.height >> scale) > ART_DIM)) {
        scale++;
    }
    int w = (jd.width + (1 << scale) - 1) >> scale;
    int h = (jd.height + (1 << scale) - 1) >> scale;
    if (w > ART_DIM || h > ART_DIM || w < 8 || h < 8) {
        ESP_LOGW(TAG, "unsupported art size %dx%d (scale %d)", w, h, scale);
        return;
    }

    s_dec_w = w;
    s_strip = heap_caps_malloc((size_t)STRIP_ROWS * w * 2, MALLOC_CAP_8BIT);
    if (!s_strip) {
        ESP_LOGW(TAG, "no memory for %d B strip", STRIP_ROWS * w * 2);
        return;
    }
    if (prepare_slot()) {
        rc = jd_decomp(&jd, outfunc, (uint8_t)scale);
        if (rc == JDR_OK && !s_write_err) {
            free(s_strip);
            s_strip = NULL;
            commit(w, h, "JPEG", t0);
            return;
        }
        ESP_LOGW(TAG, "jd_decomp %d%s", rc, s_write_err ? " (flash write)" : "");
    }
    free(s_strip);
    s_strip = NULL;
}

/* TJPGD's 4 KB work pool lives only for the decode (it used to be static) */
static void decode_jpeg(FILE *f, int64_t t0)
{
    uint8_t *pool = heap_caps_malloc(JPEG_POOL, MALLOC_CAP_8BIT);
    if (!pool) {
        ESP_LOGW(TAG, "no memory for the JPEG pool");
        return;
    }
    decode_jpeg_in(f, t0, pool);
    free(pool);
}

static void art_task(void *arg)
{
    (void)arg;
    static const uint8_t PNG_SIG[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    for (;;) {
        if (xSemaphoreTake(s_sem, portMAX_DELAY) != pdTRUE || !s_part) {
            continue;
        }
        FILE *f = fopen(ART_PATH, "rb");
        if (!f) {
            ESP_LOGW(TAG, "no art file");
            continue;
        }
        int64_t t0 = esp_timer_get_time();
        unsigned char sig[8];
        size_t nsig = fread(sig, 1, sizeof(sig), f);
        rewind(f);
        if (nsig == sizeof(sig) && memcmp(sig, PNG_SIG, sizeof(sig)) == 0) {
            decode_png(f, t0);
        } else if (nsig >= 4 && memcmp(sig, "R565", 4) == 0) {
            decode_raw(f, t0);
        } else {
            decode_jpeg(f, t0);
        }
        fclose(f);
        if (strcmp(s_art_id, s_pending_id) != 0) {
            /* decode failed: forget it so the phone is asked to resend */
            ESP_LOGW(TAG, "art %s not applied", s_pending_id);
            s_pending_id[0] = '\0';
        }
        /* The UI picks up a new generation within 1 s. Pacing publishes keeps
         * the mapping two generations back (which we unmap) off the screen. */
        vTaskDelay(pdMS_TO_TICKS(1500));
    }
}

void art_saved(const char *id)
{
    snprintf(s_pending_id, sizeof(s_pending_id), "%s", id ? id : "");
    if (s_sem) {
        xSemaphoreGive(s_sem);
    }
}

void art_clear(void)
{
    taskENTER_CRITICAL(&s_lock);
    s_ready = false;
    s_gen++;
    taskEXIT_CRITICAL(&s_lock);
    memset(s_art_id, 0, sizeof(s_art_id));
}
