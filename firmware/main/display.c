#include "display.h"

#include "esp_log.h"
#include "driver/gpio.h"
#include "esp_lvgl_port.h"
#include "lvgl_private.h"         /* lv_display_t.flush_cb */
#include "config.h"

static const char *TAG = "display";

/* ---- picture pipeline (config lcd_exposure .. lcd_sharpen, lcd_sat) ------
 * The panel has no colour-enhancement registers, so tone, colour and
 * sharpening (picture.c) run in the flush callback, in place, on native (not
 * yet byte-swapped) pixels: the partial buffer is re-rendered for every
 * frame, so nothing accumulates. Defaults skip the pass entirely. The area is
 * the logical (unrotated) one and the buffer stride is its width. */
#include "picture.h"

static void pic_apply(const lv_area_t *area, uint8_t *px_map)
{
    picture_apply((uint16_t *)px_map, lv_area_get_width(area), lv_area_get_height(area));
}

static void pic_from_cfg(void)
{
    const picture_params_t p = {
        .exposure = g_cfg.lcd_exposure,
        .contrast = g_cfg.lcd_contrast,
        .gamma = g_cfg.lcd_gamma,
        .highlights = g_cfg.lcd_highlights,
        .shadows = g_cfg.lcd_shadows,
        .warmth = g_cfg.lcd_warmth,
        .tint = g_cfg.lcd_tint,
        .vibrance = g_cfg.lcd_vibrance,
        .sat = g_cfg.lcd_sat,
        .sharpen = g_cfg.lcd_sharpen,
    };
    picture_set(&p);
}

#if !CONFIG_DESKCLOCK_QEMU
static lv_display_flush_cb_t s_port_flush;

/* Wraps esp_lvgl_port's flush (which byte-swaps for SPI, so this must run first) */
static void pic_flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
    pic_apply(area, px_map);
    s_port_flush(disp, area, px_map);
}
#endif

void display_set_picture(void)
{
    /* Under the LVGL lock no flush is running, so the table swap is clean;
     * then redraw everything so the change shows now, not at the next update */
    if (lvgl_port_lock(1000)) {
        pic_from_cfg();
        lv_display_t *d = lv_display_get_default();
        if (d) {
            lv_obj_invalidate(lv_screen_active());
            lv_obj_invalidate(lv_layer_top());
            lv_obj_invalidate(lv_layer_sys());
        }
        lvgl_port_unlock();
    } else {
        pic_from_cfg();     /* still safe: a flush reads the other half */
    }
}

/* ---- frame-time counters (cumulative; /status reports them and a poller
 * diffs two samples). Updated from LVGL display events in the LVGL task. */
#include "esp_timer.h"
static volatile uint32_t s_frames;
static volatile uint64_t s_render_us, s_wait_us;
static volatile uint32_t s_render_max_us;
static int64_t s_t_render, s_t_wait;

static void gfx_event_cb(lv_event_t *e)
{
    int64_t now = esp_timer_get_time();
    switch (lv_event_get_code(e)) {
    case LV_EVENT_RENDER_START:
        s_t_render = now;
        break;
    case LV_EVENT_RENDER_READY: {
        uint32_t d = (uint32_t)(now - s_t_render);
        s_render_us += d;
        if (d > s_render_max_us) {
            s_render_max_us = d;
        }
        s_frames++;
        break;
    }
    case LV_EVENT_FLUSH_WAIT_START:
        s_t_wait = now;
        break;
    case LV_EVENT_FLUSH_WAIT_FINISH:
        s_wait_us += (uint64_t)(now - s_t_wait);
        break;
    default:
        break;
    }
}

static void gfx_attach(lv_display_t *disp)
{
    lv_display_add_event_cb(disp, gfx_event_cb, LV_EVENT_ALL, NULL);
}

void display_gfx_stats(display_gfx_t *out)
{
    out->frames = s_frames;
    out->render_us = s_render_us;
    out->wait_us = s_wait_us;
    out->render_max_us = s_render_max_us;
    s_render_max_us = 0;    /* max since the previous read */
}

/* The controller's native frame is 320x240 landscape; the glass is mounted
 * rotated 90 degrees behind the portrait bezel. LVGL is created at the native
 * size and rotated in hardware (MADCTL MV), which gives a 240x320 logical UI
 * and a full-panel flush with no software rotation buffer. */
#define PANEL_H_RES 320
#define PANEL_V_RES 240
#define LCD_H_RES   240
#define LCD_V_RES   320

#if CONFIG_DESKCLOCK_QEMU

/* QEMU has no SPI bus and no ILI9341, but Espressif's QEMU fork provides a
 * virtual RGB panel whose frame buffer lives in the emulator, not in ESP32
 * RAM. LVGL is registered by hand here because esp_lvgl_port's RGB path is
 * gated on SOC_LCDCAM_RGB_LCD_SUPPORTED, which the plain ESP32 does not have. */

#include "esp_lcd_qemu_rgb.h"
#include "esp_lcd_panel_ops.h"

#define QEMU_BUF_LINES 24

static esp_lcd_panel_handle_t s_qpanel;
static uint8_t s_qbuf_a[LCD_H_RES * QEMU_BUF_LINES * 2];
static uint8_t s_qbuf_b[LCD_H_RES * QEMU_BUF_LINES * 2];

static void qemu_flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
    pic_apply(area, px_map);
    esp_lcd_panel_draw_bitmap(s_qpanel, area->x1, area->y1,
                              area->x2 + 1, area->y2 + 1, px_map);
    lv_display_flush_ready(disp);
}

void display_init(void)
{
    /* Core 1 belongs to drawing: Wi-Fi, lwIP, httpd, net and the LED ring run
     * on core 0, so a long frame never waits behind them. */
    const lvgl_port_cfg_t lvgl_cfg = {
        .task_priority = 4,
        .task_stack = 7168,
        .task_affinity = 1,
        .task_max_sleep_ms = 500,
        .task_stack_caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_DEFAULT,
        .timer_period_ms = 5,
    };
    ESP_ERROR_CHECK(lvgl_port_init(&lvgl_cfg));

    esp_lcd_rgb_qemu_config_t qcfg = {
        .width = LCD_H_RES,
        .height = LCD_V_RES,
        .bpp = RGB_QEMU_BPP_16,
    };
    ESP_ERROR_CHECK(esp_lcd_new_rgb_qemu(&qcfg, &s_qpanel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(s_qpanel));

    lv_display_t *disp = lv_display_create(LCD_H_RES, LCD_V_RES);
    if (!disp) {
        ESP_LOGE(TAG, "lv_display_create failed");
        return;
    }
    gfx_attach(disp);
    lv_display_set_flush_cb(disp, qemu_flush_cb);
    lv_display_set_buffers(disp, s_qbuf_a, s_qbuf_b, sizeof(s_qbuf_a),
                           LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_default(disp);
    pic_from_cfg();

    ESP_LOGI(TAG, "QEMU RGB panel %dx%d (run with: idf.py qemu --graphics monitor)",
             LCD_H_RES, LCD_V_RES);
}

void display_apply_tuning(int vrh, int vcomh, int vcoml, int voff)
{
    (void)vrh; (void)vcomh; (void)vcoml; (void)voff;   /* no analogue panel in QEMU */
}

void display_set_refresh(int hz)
{
    (void)hz;
}

#else /* real hardware */

#include "driver/spi_master.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_ili9341.h"
#include <string.h>

/* "vivid" = Adafruit_ILI9341's analogue setup (VCOM 3E/28, offset 86,
 * steeper gamma): deeper blacks on MSP28xx panels than the component's
 * default, which is tuned for Espressif's own kit panel ("soft").
 * MADCTL/COLMOD/SLPOUT are left to the driver. */
static const ili9341_lcd_init_cmd_t vivid_init[] = {
    {0xEF, (uint8_t []){0x03, 0x80, 0x02}, 3, 0},
    {0xCF, (uint8_t []){0x00, 0xC1, 0x30}, 3, 0},
    {0xED, (uint8_t []){0x64, 0x03, 0x12, 0x81}, 4, 0},
    {0xE8, (uint8_t []){0x85, 0x00, 0x78}, 3, 0},
    {0xCB, (uint8_t []){0x39, 0x2C, 0x00, 0x34, 0x02}, 5, 0},
    {0xF7, (uint8_t []){0x20}, 1, 0},
    {0xEA, (uint8_t []){0x00, 0x00}, 2, 0},
    {0xC0, (uint8_t []){0x23}, 1, 0},
    {0xC1, (uint8_t []){0x10}, 1, 0},
    {0xC5, (uint8_t []){0x3E, 0x28}, 2, 0},
    {0xC7, (uint8_t []){0x86}, 1, 0},
    {0xB1, (uint8_t []){0x00, 0x18}, 2, 0},
    {0xB6, (uint8_t []){0x08, 0x82, 0x27}, 3, 0},
    {0xF2, (uint8_t []){0x00}, 1, 0},
    {0x26, (uint8_t []){0x01}, 1, 0},
    {0xE0, (uint8_t []){0x0F, 0x31, 0x2B, 0x0C, 0x0E, 0x08, 0x4E, 0xF1,
                        0x37, 0x07, 0x10, 0x03, 0x0E, 0x09, 0x00}, 15, 0},
    {0xE1, (uint8_t []){0x00, 0x0E, 0x14, 0x03, 0x11, 0x07, 0x31, 0xC1,
                        0x48, 0x08, 0x0F, 0x0C, 0x31, 0x36, 0x0F}, 15, 0},
};
static ili9341_vendor_config_t vivid_cfg = {
    .init_cmds = vivid_init,
    .init_cmds_size = sizeof(vivid_init) / sizeof(vivid_init[0]),
};


/* SPI3 (VSPI): SCK 18 / MOSI 23 / MISO 19 / CS 5 are its IO_MUX pins, so the
 * bus bypasses the GPIO matrix and can run at 80 MHz (SPI2 on these pins was
 * routed through the matrix and capped at 40 MHz). */
#define LCD_HOST    SPI3_HOST

#define PIN_SCK     18
#define PIN_MOSI    23
#define PIN_MISO    19
#define PIN_CS      5
#define PIN_DC      21
#define PIN_RST     22

/* config lcd_mhz (20..80, boot-time). The ESP32 can only make 80 or <= 40 MHz;
 * on this wiring 80 MHz corrupts pixel data (init is fine thanks to the
 * two-speed bring-up), so the default is 40. */
#define LCD_PCLK_HZ ((g_cfg.lcd_mhz >= 20 && g_cfg.lcd_mhz <= 80 ? g_cfg.lcd_mhz : 40) * 1000 * 1000)

static esp_lcd_panel_io_handle_t s_io;

static void send_tuning(int vrh, int vcomh, int vcoml, int voff)
{
    if (!s_io) {
        return;
    }
    esp_lcd_panel_io_tx_param(s_io, 0xC0, (uint8_t[]){ (uint8_t)vrh }, 1);
    esp_lcd_panel_io_tx_param(s_io, 0xC5, (uint8_t[]){ (uint8_t)vcomh, (uint8_t)vcoml }, 2);
    /* nVM=1 enables the offset register; VMF 64 = no offset */
    esp_lcd_panel_io_tx_param(s_io, 0xC7, (uint8_t[]){ (uint8_t)(0x80 | voff) }, 1);
    ESP_LOGI(TAG, "tuning GVDD %d VCOMH %d VCOML %d offset %d", vrh, vcomh, vcoml, voff - 64);
}

/* FRMCTR1 RTNA (DIVA = 0): ILI9341 datasheet frame-rate table. */
static uint8_t rtna_for(int hz)
{
    static const struct { uint8_t hz, rtna; } t[] = {
        {119, 0x10}, {112, 0x11}, {106, 0x12}, {100, 0x13}, {95, 0x14}, {90, 0x15},
        {86, 0x16}, {83, 0x17}, {79, 0x18}, {76, 0x19}, {73, 0x1A}, {70, 0x1B},
    };
    for (size_t i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
        if (hz >= t[i].hz) {
            return t[i].rtna;
        }
    }
    return 0x1B;
}

static void send_refresh(int hz)
{
    if (s_io) {
        esp_lcd_panel_io_tx_param(s_io, 0xB1, (uint8_t[]){ 0x00, rtna_for(hz) }, 2);
        ESP_LOGI(TAG, "panel scan %d Hz (RTNA 0x%02X)", hz, rtna_for(hz));
    }
}

void display_set_refresh(int hz)
{
    if (lvgl_port_lock(1000)) {
        send_refresh(hz);
        lvgl_port_unlock();
    }
}

void display_apply_tuning(int vrh, int vcomh, int vcoml, int voff)
{
    if (lvgl_port_lock(1000)) {
        send_tuning(vrh, vcomh, vcoml, voff);
        lvgl_port_unlock();
    }
}

void display_init(void)
{
    spi_bus_config_t bus = {
        .sclk_io_num = PIN_SCK,
        .mosi_io_num = PIN_MOSI,
        .miso_io_num = PIN_MISO,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = LCD_H_RES * 32 * 2,
        /* SPI interrupt on core 1, with the LVGL task that issues every
         * transfer. Registered from app_main it landed on core 0, and a crash
         * dump (2026-11-30) showed the bus-lock ISR on core 0 dereferencing a
         * NULL acquiring device while taskLVGL on core 1 was inside the lock:
         * a cross-core race between queued pixel DMA and the polled
         * CASET/RASET commands of each draw_bitmap. */
        .isr_cpu_id = ESP_INTR_CPU_AFFINITY_1,
    };
    ESP_ERROR_CHECK(spi_bus_initialize(LCD_HOST, &bus, SPI_DMA_CH_AUTO));

    esp_lcd_panel_io_handle_t io = NULL;

    esp_lcd_panel_io_spi_config_t io_cfg = {
        .dc_gpio_num = PIN_DC,
        .cs_gpio_num = PIN_CS,
        .pclk_hz = 40 * 1000 * 1000,   /* init always at 40 MHz */
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
        .spi_mode = 0,
        .trans_queue_depth = 10,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)LCD_HOST, &io_cfg, &io));
    /* after the bus and the DC/CS pins are configured.
     * Strongest pad drive (~40 mA) on the outgoing lines: sharper edges over
     * the jumper wires, needed for 80 MHz. */
    gpio_set_drive_capability(PIN_SCK, GPIO_DRIVE_CAP_3);
    gpio_set_drive_capability(PIN_MOSI, GPIO_DRIVE_CAP_3);
    gpio_set_drive_capability(PIN_CS, GPIO_DRIVE_CAP_3);
    gpio_set_drive_capability(PIN_DC, GPIO_DRIVE_CAP_3);

    bool vivid = strcmp(g_cfg.lcd_profile, "soft") != 0;
    ESP_LOGI(TAG, "panel profile %s", vivid ? "vivid" : "soft");

    esp_lcd_panel_handle_t panel = NULL;
    esp_lcd_panel_dev_config_t panel_cfg = {
        .vendor_config = vivid ? &vivid_cfg : NULL,
        .reset_gpio_num = PIN_RST,
        /* The LVGL framebuffer is RGB565 and esp_lvgl_port already hands the
         * panel the original word order (swap_bytes=true compensates for the
         * little-endian buffer). Setting the ILI9341 BGR bit on top of that
         * swaps red and blue: the quake dot rendered cyan and green/amber
         * segments rendered blue. Keep the controller in RGB order. */
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_ili9341(io, &panel_cfg, &panel));
    s_io = io;

    ESP_ERROR_CHECK(esp_lcd_panel_reset(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel));
    if (vivid) {
        send_tuning(g_cfg.lcd_vrh, g_cfg.lcd_vcomh, g_cfg.lcd_vcoml, g_cfg.lcd_voff);
    }
    send_refresh(g_cfg.lcd_hz);

    /* Read the controller ID before touching MADCTL. The RDDID bytes tell us
     * whether this is really an ILI9341 or a compatible clone. */
    uint8_t id[3] = {0xFF, 0xFF, 0xFF};
    esp_err_t id_err = esp_lcd_panel_io_rx_param(io, 0x04, id, sizeof(id));
    ESP_LOGI(TAG, "panel RDDID %02X %02X %02X (%s)", id[0], id[1], id[2],
             esp_err_to_name(id_err));

    ESP_ERROR_CHECK(esp_lcd_panel_invert_color(panel, false));
    ESP_ERROR_CHECK(esp_lcd_panel_set_gap(panel, 0, 0));
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel, true));

    /* Two-speed bring-up: the controller is configured at 40 MHz above; only
     * now is the link re-opened at the configured speed for pixel data. The
     * slow panel object is abandoned, not deleted (deleting it would pulse
     * the reset pin); it is never used again. */
    if (LCD_PCLK_HZ > 40 * 1000 * 1000) {
        ESP_ERROR_CHECK(esp_lcd_panel_io_del(io));
        io_cfg.pclk_hz = LCD_PCLK_HZ;
        ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)LCD_HOST, &io_cfg, &io));
        gpio_set_drive_capability(PIN_CS, GPIO_DRIVE_CAP_3);
        gpio_set_drive_capability(PIN_DC, GPIO_DRIVE_CAP_3);
        esp_lcd_panel_dev_config_t fast_cfg = panel_cfg;
        fast_cfg.reset_gpio_num = -1;
        fast_cfg.vendor_config = NULL;
        ESP_ERROR_CHECK(esp_lcd_new_panel_ili9341(io, &fast_cfg, &panel));
        s_io = io;
        ESP_LOGI(TAG, "pixel link switched to %d MHz", LCD_PCLK_HZ / 1000000);
    }

    /* Core 1 belongs to drawing: Wi-Fi, lwIP, httpd, net and the LED ring run
     * on core 0, so a long frame never waits behind them. */
    const lvgl_port_cfg_t lvgl_cfg = {
        .task_priority = 4,
        .task_stack = 7168,
        .task_affinity = 1,
        .task_max_sleep_ms = 500,
        .task_stack_caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_DEFAULT,
        .timer_period_ms = 5,
    };
    ESP_ERROR_CHECK(lvgl_port_init(&lvgl_cfg));

    const lvgl_port_display_cfg_t disp_cfg = {
        .io_handle = io,
        .panel_handle = panel,
        /* Keep the original two 24-line buffers. Single buffering makes LVGL
         * wait for a flush-done callback before every frame; on this SPI panel
         * that wait wedged the UI task after the first (provisioning) frame.
         * The extra 11.5 KB is affordable now that WSS/mDNS are not both
         * competing for the heap. */
        .buffer_size = LCD_H_RES * 24,
        .double_buffer = true,
        .hres = PANEL_H_RES,
        .vres = PANEL_V_RES,
        .monochrome = false,
        /* Baseline MADCTL. lv_display_set_rotation(270) below asks
         * esp_lvgl_port to flip this to MV=1, MX=0, MY=0. The glass is
         * horizontally mirrored in the bezel, so clearing MX cancels it and
         * the 240x320 UI reads upright. */
        .rotation = {
            .swap_xy = false,
            .mirror_x = true,
            .mirror_y = false,
        },
        .color_format = LV_COLOR_FORMAT_RGB565,
        .flags = {
            .buff_dma = true,
            .buff_spiram = false,
            .swap_bytes = true,
        },
    };
    lv_display_t *disp = lvgl_port_add_disp(&disp_cfg);
    if (!disp) {
        ESP_LOGE(TAG, "lvgl_port_add_disp failed");
        return;
    }
    ESP_LOGI(TAG, "LVGL display added");
    lvgl_port_lock(0);
    gfx_attach(disp);
    s_port_flush = disp->flush_cb;
    lv_display_set_flush_cb(disp, pic_flush_cb);
    pic_from_cfg();
    lvgl_port_unlock();

    /* Rotate the 240x320 logical UI into the 320x240 panel frame. The panel
     * MADCTL does the rotation in hardware, so no third buffer is needed.
     * This touches LVGL state, so it must run under the port mutex. */
    lvgl_port_lock(0);
    lv_display_set_rotation(disp, LV_DISPLAY_ROTATION_270);
    lvgl_port_unlock();
    ESP_LOGI(TAG, "LVGL rotation 270 applied");

    ESP_LOGI(TAG, "ILI9341 %dx%d native, %dx%d UI on SPI3, %d MHz",
             PANEL_H_RES, PANEL_V_RES, LCD_H_RES, LCD_V_RES, LCD_PCLK_HZ / 1000000);
}

#endif /* CONFIG_DESKCLOCK_QEMU */
