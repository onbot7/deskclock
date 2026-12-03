/* Desk clock updater (factory slot).
 *
 * The clock reboots into this app on POST /cmd {"update":true}. It joins the
 * Wi-Fi saved by the clock (same NVS), shows "UPDATE" with the IP and waits
 * for POST /ota (X-Auth-Token, body = the clock's .bin), writes it to ota_0
 * with a progress bar, then boots it. No upload within 3 minutes: it boots
 * the clock again. A clock build that crashes before marking itself valid is
 * rolled back to here by the bootloader, so a bad image can't brick it. */

#include <stdio.h>
#include <string.h>
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_lcd_ili9341.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "ufont.h"
#include "esp_flash.h"
#include "freertos/semphr.h"

static const char *TAG = "updater";


/* same wiring as the clock (main/display.c, CONFIG_DESKCLOCK_BL_GPIO) */
#define LCD_HOST SPI3_HOST
#define PIN_SCK 18
#define PIN_MOSI 23
#define PIN_MISO 19
#define PIN_CS 5
#define PIN_DC 21
#define PIN_RST 22
#define PIN_BL 27
#define WAIT_S 180

#define BE(c) ((uint16_t)(((c) >> 8) | ((c) << 8)))   /* RGB565 as sent on SPI */
#define WHITE BE(0xFFFF)
#define GREY BE(0x2104)
#define GREY_TEXT BE(0x8410)
#define BLACK 0

static esp_lcd_panel_handle_t s_panel;
static SemaphoreHandle_t s_done;

static bool trans_done(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *e, void *ctx)
{
    (void)io;
    (void)e;
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR((SemaphoreHandle_t)ctx, &woken);
    return woken == pdTRUE;
}

/* draw_bitmap only queues the DMA; the buffer must stay untouched until it
 * is sent, or the next line's pixels go out instead (lines repeated) */
static void push(int x0, int y0, int x1, int y1, const void *buf)
{
    esp_lcd_panel_draw_bitmap(s_panel, x0, y0, x1, y1, buf);
    xSemaphoreTake(s_done, pdMS_TO_TICKS(500));
}
static uint16_t s_line[320 * 8];
static char s_token[48];
static char s_ip[20] = "";
static volatile bool s_started;
static volatile int s_progress = -1;

/* ---- screen: fastboot style, 240x320 portrait --------------------------- */

/* With swap_xy on (set in lcd_init) this panel's column is the screen's x and
 * its row the screen's y, so screen coordinates go straight to draw_bitmap. */
static void fill(int x, int y, int w, int h, uint16_t c)
{
    int x1 = x + w - 1, y1 = y + h - 1;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x1 > 239) x1 = 239;
    if (y1 > 319) y1 = 319;
    int pw = x1 - x + 1;
    if (pw <= 0 || y1 < y) {
        return;
    }
    int rows = (int)(sizeof(s_line) / sizeof(s_line[0])) / pw;
    for (int i = 0; i < pw * rows; i++) {
        s_line[i] = c;
    }
    for (int r = y; r <= y1; r += rows) {
        int n = (y1 - r + 1) < rows ? (y1 - r + 1) : rows;
        push(x, r, x1 + 1, r + n, s_line);
    }
}

/* colour (0xRRGGBB) at 4-bit alpha over black, as sent on the wire */
static uint16_t shade(uint32_t rgb, int a)
{
    uint32_t r = ((rgb >> 16) & 0xFF) * a / 15, g = ((rgb >> 8) & 0xFF) * a / 15, b = (rgb & 0xFF) * a / 15;
    return BE((uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)));
}

static int text_width(const ufont_t *f, const char *s)
{
    int w = 0;
    for (; *s; s++) {
        if (*s >= 32 && *s < 127) {
            w += f->g[*s - 32].adv;
        }
    }
    return w;
}

/* One text band: a full-width strip of the font's height, black behind.
 * Runs: pairs of (text, colour) drawn one after another from x. */
static uint16_t s_band[240 * 26];

static void band(int y, const ufont_t *f, int x, int nruns, const char *const *txt, const uint32_t *col)
{
    int h = f->h;
    memset(s_band, 0, sizeof(uint16_t) * 240 * h);
    for (int r = 0; r < nruns; r++) {
        for (const char *p = txt[r]; *p; p++) {
            if (*p < 32 || *p > 126) {
                continue;
            }
            const ufont_glyph_t *g = &f->g[*p - 32];
            int stride = (g->w + 1) / 2;
            for (int yy = 0; yy < h; yy++) {
                const uint8_t *row = f->bits + g->off + (size_t)yy * stride;
                for (int xx = 0; xx < g->w; xx++) {
                    int px = x + g->xoff + xx;
                    int a = (xx & 1) ? (row[xx >> 1] & 0x0F) : (row[xx >> 1] >> 4);
                    if (a && px >= 0 && px < 240) {
                        s_band[yy * 240 + px] = shade(col[r], a);
                    }
                }
            }
            x += g->adv;
        }
    }
    push(0, y, 240, y + h, s_band);
}

static void text1(int y, const ufont_t *f, int x, const char *t, uint32_t c)
{
    band(y, f, x, 1, &t, &c);
}

static void text_right(int y, const ufont_t *f, int right, const char *t, uint32_t c)
{
    text1(y, f, right - text_width(f, t), t, c);
}

/* "Label: value" with the value in colour */
static void kv(int i, const char *label, const char *value, uint32_t c)
{
    char l[32];
    snprintf(l, sizeof(l), "%s: ", label);
    const char *t[2] = { l, value };
    const uint32_t col[2] = { 0xFFFFFF, c };
    band(220 + i * 19, &ufont_body, 12, 2, t, col);
}

#define FB_RED 0xE8453C
#define FB_GREEN 0x4CAF50
#define BAR_Y 212

static void triangle(int x, int y, int w, int h, uint32_t c)
{
    for (int r = 0; r < h; r++) {
        int half = (w * (r + 1)) / (2 * h);
        fill(x + w / 2 - half, y + r, 2 * half + 1, 1, shade(c, 15));
    }
    fill(x + w / 2 - 1, y + h / 3, 3, h / 3, 0);         /* "!" */
    fill(x + w / 2 - 1, y + h - 6, 3, 3, 0);
}

static void status(const char *s)
{
    kv(2, "Status", s, strstr(s, "FAIL") || strstr(s, "BAD") || strstr(s, "CUT") ? FB_RED : FB_GREEN);
}

static void bar(int pct, size_t bytes)
{
    static int drawn = -1;
    int w = 216 * pct / 100;
    if (drawn < 0 || w < drawn) {
        fill(12, BAR_Y, 216, 3, shade(0xFFFFFF, 3));
        drawn = 0;
    }
    if (w > drawn) {
        fill(12 + drawn, BAR_Y, w - drawn, 3, shade(FB_GREEN, 15));
        drawn = w;
    }
    char v[40];
    snprintf(v, sizeof(v), "%d%%  (%u KB)", pct, (unsigned)(bytes / 1024));
    kv(0, "Progress", v, FB_GREEN);
}

/* the flash chip, from its JEDEC id (manufacturer, then 2^n bytes) */
static void flash_chip(char *out, size_t len)
{
    uint32_t id = 0;
    if (esp_flash_read_id(NULL, &id) != ESP_OK) {
        snprintf(out, len, "unknown");
        return;
    }
    const char *m;
    switch ((id >> 16) & 0xFF) {
    case 0xEF: m = "Winbond"; break;
    case 0xC8: m = "GigaDevice"; break;
    case 0x68: m = "Boya"; break;
    case 0x20: m = "XMC"; break;
    case 0xC2: m = "Macronix"; break;
    case 0x5E: m = "Zbit"; break;
    case 0x85: m = "Puya"; break;
    case 0x0B: m = "XTX"; break;
    case 0x1C: m = "EON"; break;
    case 0xA1: m = "Fudan"; break;
    default: m = "unknown"; break;
    }
    int cap = id & 0xFF;
    unsigned mb = cap >= 20 && cap <= 26 ? (1u << cap) >> 20 : 0;
    snprintf(out, len, "%s %u MB (%06lX)", m, mb, (unsigned long)id);
}

static void screen_init(void)
{
    fill(0, 0, 240, 320, BLACK);
    text_right(44, &ufont_body, 206, "Do not unplug", 0xFFFFFF);
    fill(212, 36, 22, 34, shade(0xD9DCEE, 15));         /* pale menu tab */
    for (int i = 0; i < 6; i++) {                        /* its ">" chevron */
        fill(219 + i, 47 + i, 2, 2, shade(0x3A3A48, 15));
        fill(219 + i, 58 - i, 2, 2, shade(0x3A3A48, 15));
    }
    text_right(92, &ufont_body, 228, "Firmware update", 0xFFFFFF);
    triangle(12, 150, 30, 26, FB_RED);
    text1(180, &ufont_title, 12, "Update Mode", FB_RED);
    fill(12, BAR_Y, 216, 3, shade(0xFFFFFF, 3));
    char chip[40];
    flash_chip(chip, sizeof(chip));
    kv(0, "Progress", "waiting", 0xFFFFFF);
    kv(1, "Clock IP", "connecting", 0xFFFFFF);
    kv(2, "Status", "starting", FB_GREEN);
    kv(3, "Boot slot", "updater", 0xFFFFFF);
    kv(4, "Flash", chip, 0xFFFFFF);
}

static void lcd_init(void)
{
    gpio_reset_pin(PIN_BL);
    gpio_set_direction(PIN_BL, GPIO_MODE_OUTPUT);
    gpio_set_level(PIN_BL, 1);
    spi_bus_config_t bus = {
        .sclk_io_num = PIN_SCK, .mosi_io_num = PIN_MOSI, .miso_io_num = PIN_MISO,
        .quadwp_io_num = -1, .quadhd_io_num = -1, .max_transfer_sz = sizeof(s_line),
    };
    ESP_ERROR_CHECK(spi_bus_initialize(LCD_HOST, &bus, SPI_DMA_CH_AUTO));
    esp_lcd_panel_io_handle_t io;
    esp_lcd_panel_io_spi_config_t io_cfg = {
        .dc_gpio_num = PIN_DC, .cs_gpio_num = PIN_CS, .pclk_hz = 40 * 1000 * 1000,
        .lcd_cmd_bits = 8, .lcd_param_bits = 8, .spi_mode = 0, .trans_queue_depth = 4,
        .on_color_trans_done = trans_done,
    };
    s_done = xSemaphoreCreateBinary();
    io_cfg.user_ctx = s_done;
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)LCD_HOST, &io_cfg, &io));
    esp_lcd_panel_dev_config_t pc = {
        .reset_gpio_num = PIN_RST, .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB, .bits_per_pixel = 16,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_ili9341(io, &pc, &s_panel));
    esp_lcd_panel_reset(s_panel);
    esp_lcd_panel_init(s_panel);
    esp_lcd_panel_invert_color(s_panel, false);
    esp_lcd_panel_swap_xy(s_panel, true);
    esp_lcd_panel_mirror(s_panel, false, false);
    esp_lcd_panel_disp_on_off(s_panel, true);
    screen_init();
}

/* ---- Wi-Fi -------------------------------------------------------------- */

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT && (id == WIFI_EVENT_STA_START || id == WIFI_EVENT_STA_DISCONNECTED)) {
        esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = data;
        snprintf(s_ip, sizeof(s_ip), IPSTR, IP2STR(&e->ip_info.ip));
        ESP_LOGI(TAG, "ip %s", s_ip);
    }
}

static bool nvs_str(nvs_handle_t h, const char *k, char *out, size_t len)
{
    size_t n = len;
    return nvs_get_str(h, k, out, &n) == ESP_OK && out[0];
}

static bool wifi_start(void)
{
    wifi_config_t wc = { 0 };
    nvs_handle_t h;
    bool ok = false;
    if (nvs_open("cfg", NVS_READONLY, &h) == ESP_OK) {
        ok = nvs_str(h, "wifi_ssid", (char *)wc.sta.ssid, sizeof(wc.sta.ssid));
        nvs_str(h, "wifi_pass", (char *)wc.sta.password, sizeof(wc.sta.password));
        nvs_str(h, "api_token", s_token, sizeof(s_token));
        nvs_close(h);
    }
    if (!ok) {
        return false;
    }
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL);
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wc));
    esp_wifi_set_ps(WIFI_PS_NONE);
    ESP_ERROR_CHECK(esp_wifi_start());
    return true;
}

/* ---- HTTP --------------------------------------------------------------- */

static esp_err_t h_health(httpd_req_t *req)
{
    char b[64];
    snprintf(b, sizeof(b), "{\"ok\":true,\"updater\":true,\"progress\":%d}", s_progress);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, b);
}

static void restart_cb(void *arg)
{
    (void)arg;
    esp_restart();
}

static void restart_soon(void)
{
    esp_timer_handle_t t;
    esp_timer_create_args_t a = { .callback = restart_cb, .name = "rst" };
    esp_timer_create(&a, &t);
    esp_timer_start_once(t, 1500 * 1000);
}

static esp_err_t fail(httpd_req_t *req, const char *status_line, const char *msg)
{
    status(msg);
    s_progress = -1;
    s_started = false;
    httpd_resp_set_status(req, status_line);
    httpd_resp_set_type(req, "application/json");
    char b[96];
    snprintf(b, sizeof(b), "{\"error\":\"%s\"}", msg);
    return httpd_resp_sendstr(req, b);
}

static esp_err_t h_ota(httpd_req_t *req)
{
    char tok[48] = "";
    httpd_req_get_hdr_value_str(req, "X-Auth-Token", tok, sizeof(tok));
    if (!s_token[0] || strcmp(tok, s_token) != 0) {
        httpd_resp_set_status(req, "401 Unauthorized");
        return httpd_resp_sendstr(req, "{\"error\":\"token\"}");
    }
    const esp_partition_t *part =
        esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0, NULL);
    size_t total = req->content_len;
    if (!part || total < 64 * 1024 || total > part->size) {
        return fail(req, "400 Bad Request", "BAD SIZE");
    }
    s_started = true;
    s_progress = 0;
    status("checking");
    bar(0, 0);
    static char buf[4096];
    size_t got = 0;
    int timeouts = 0;
    /* Look at the image before erasing anything: ESP32 app image (0xE9),
     * app description (0xABCD5432) right after the 32 header bytes, and the
     * project name "deskclock", so a wrong file can't replace the clock. */
    while (got < 0x80) {
        int r = httpd_req_recv(req, buf + got, 0x80 - got);
        if (r == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 3) {
            continue;
        }
        if (r <= 0) {
            return fail(req, "400 Bad Request", "UPLOAD CUT");
        }
        timeouts = 0;
        got += (size_t)r;
    }
    const uint8_t *b = (const uint8_t *)buf;
    uint32_t desc_magic = b[0x20] | (b[0x21] << 8) | (b[0x22] << 16) | ((uint32_t)b[0x23] << 24);
    if (b[0] != 0xE9 || desc_magic != 0xABCD5432u ||
        strncmp((const char *)b + 0x20 + 48, "deskclock", 32) != 0) {
        return fail(req, "400 Bad Request", "NOT CLOCK FIRMWARE");
    }
    status("preparing");
    esp_ota_handle_t h;
    if (esp_ota_begin(part, total, &h) != ESP_OK) {
        return fail(req, "500 Internal Server Error", "ERASE FAILED");
    }
    status("writing");
    if (esp_ota_write(h, buf, got) != ESP_OK) {
        esp_ota_abort(h);
        return fail(req, "500 Internal Server Error", "WRITE FAILED");
    }
    while (got < total) {
        int r = httpd_req_recv(req, buf, total - got < sizeof(buf) ? total - got : sizeof(buf));
        if (r == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 3) {
            continue;
        }
        if (r <= 0) {
            esp_ota_abort(h);
            return fail(req, "400 Bad Request", "UPLOAD CUT");
        }
        timeouts = 0;
        if (esp_ota_write(h, buf, r) != ESP_OK) {
            esp_ota_abort(h);
            return fail(req, "500 Internal Server Error", "WRITE FAILED");
        }
        got += (size_t)r;
        int pct = (int)(got * 100 / total);
        if (pct != s_progress) {
            s_progress = pct;
            bar(pct, got);
        }
    }
    if (esp_ota_end(h) != ESP_OK) {
        return fail(req, "400 Bad Request", "BAD IMAGE");
    }
    if (esp_ota_set_boot_partition(part) != ESP_OK) {
        return fail(req, "500 Internal Server Error", "BOOT SET FAILED");
    }
    bar(100, total);
    status("done, restarting");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, "{\"ok\":true}");
    restart_soon();
    return ESP_OK;
}

static void http_start(void)
{
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.server_port = 8266;
    cfg.recv_wait_timeout = 10;
    cfg.stack_size = 6144;
    httpd_handle_t s;
    if (httpd_start(&s, &cfg) != ESP_OK) {
        status("HTTP FAILED");
        return;
    }
    httpd_uri_t health = { .uri = "/health", .method = HTTP_GET, .handler = h_health };
    httpd_uri_t ota = { .uri = "/ota", .method = HTTP_POST, .handler = h_ota };
    httpd_register_uri_handler(s, &health);
    httpd_register_uri_handler(s, &ota);
}

/* Back to the clock if it has a valid image. */
static void boot_clock(void)
{
    const esp_partition_t *p =
        esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0, NULL);
    esp_app_desc_t d;
    if (p && esp_ota_get_partition_description(p, &d) == ESP_OK &&
        esp_ota_set_boot_partition(p) == ESP_OK) {
        status("back to the clock");
        vTaskDelay(pdMS_TO_TICKS(800));
        esp_restart();
    }
    status("no clock image");
}

void app_main(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGE(TAG, "NVS needs erase; leaving it alone (clock settings)");
    }
    lcd_init();
    if (!wifi_start()) {
        status("no Wi-Fi saved");
    } else {
        status("connecting");
        http_start();
    }
    bool shown = false;
    for (int s = 0;; s++) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        if (s_ip[0] && !shown) {
            shown = true;
            kv(1, "Clock IP", s_ip, 0xFFFFFF);
            status("waiting for firmware");
        }
        if (!s_started && s >= WAIT_S) {
            boot_clock();
            s = 0;
        }
    }
}
