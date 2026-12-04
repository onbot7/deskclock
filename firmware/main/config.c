#include "config.h"

#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "sdkconfig.h"
#include "app_state.h"
#include "led.h"
#include "display.h"
#include <stddef.h>
#include "wallpaper.h"
#include "time_sync.h"

static const char *TAG = "config";
static const char *NVS_NS = "cfg";
static const uint32_t CFG_VERSION = 1;

app_config_t g_cfg;
volatile bool g_location_changed;

static const char *const k_palettes[] = { "default", "warm", "cool", "forest", "custom", "album" };

static bool str_in_list(const char *s, const char *const *list, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        if (strcmp(s, list[i]) == 0) {
            return true;
        }
    }
    return false;
}

int config_parse_hhmm(const char *s)
{
    if (!s) {
        return -1;
    }
    int h = 0, m = 0;
    if (sscanf(s, "%d:%d", &h, &m) != 2) {
        return -1;
    }
    if (h < 0 || h > 23 || m < 0 || m > 59) {
        return -1;
    }
    return h * 60 + m;
}

static void make_token(char *out, size_t len)
{
    uint32_t r[4];
    for (int i = 0; i < 4; i++) {
        r[i] = esp_random();
    }
    snprintf(out, len, "%08lx%08lx%08lx%08lx",
             (unsigned long)r[0], (unsigned long)r[1],
             (unsigned long)r[2], (unsigned long)r[3]);
}

void config_led_defaults(app_config_t *c)
{
    snprintf(c->led_mode, sizeof(c->led_mode), "rainbow");
    snprintf(c->led_palette, sizeof(c->led_palette), "default");
    c->led_speed = 128;
    c->led_intensity = 128;
    c->led_color = 0x1BA1E2;
    c->led_max_ma = 250;
}

static void set_defaults(void)
{
    memset(&g_cfg, 0, sizeof(g_cfg));
    snprintf(g_cfg.wifi_ssid, sizeof(g_cfg.wifi_ssid), "%s", CONFIG_DESKCLOCK_WIFI_SSID);
    snprintf(g_cfg.wifi_pass, sizeof(g_cfg.wifi_pass), "%s", CONFIG_DESKCLOCK_WIFI_PASSWORD);
    snprintf(g_cfg.hostname, sizeof(g_cfg.hostname), "%s", CONFIG_DESKCLOCK_HOSTNAME);
    snprintf(g_cfg.lastfm_user, sizeof(g_cfg.lastfm_user), "%s", CONFIG_DESKCLOCK_LASTFM_USER);
    snprintf(g_cfg.lastfm_key, sizeof(g_cfg.lastfm_key), "%s", CONFIG_DESKCLOCK_LASTFM_KEY);
    if (strlen(CONFIG_DESKCLOCK_API_TOKEN) > 0) {
        snprintf(g_cfg.api_token, sizeof(g_cfg.api_token), "%s", CONFIG_DESKCLOCK_API_TOKEN);
    } else {
        make_token(g_cfg.api_token, sizeof(g_cfg.api_token));
    }

    g_cfg.home_lat = strtof(CONFIG_DESKCLOCK_HOME_LAT, NULL);
    snprintf(g_cfg.city, sizeof(g_cfg.city), "New York");
    g_cfg.utc_offset_s = -5 * 3600;
    snprintf(g_cfg.boot_text, sizeof(g_cfg.boot_text), "onbot");
    g_cfg.boot_sub[0] = '\0';
    snprintf(g_cfg.boot_icon, sizeof(g_cfg.boot_icon), "clock");
    g_cfg.boot_bg = BOOT_BG_BLACK;
    g_cfg.boot_fg = 0xFFFFFF;
    g_cfg.music_hold = false;
    g_cfg.wall_rotate_min = 0;
    g_cfg.home_lon = strtof(CONFIG_DESKCLOCK_HOME_LON, NULL);

    g_cfg.wx_poll_s = 600;
    g_cfg.aqi_poll_s = 1800;
    g_cfg.usgs_poll_s = 300;
    g_cfg.app_presence_timeout_s = 30;
    g_cfg.offline_reboot_threshold_s = 120;
    g_cfg.wallpaper_index = 0;
    g_cfg.accent_rgb = 0xEC008C;
    g_cfg.accent_auto = true;
    snprintf(g_cfg.boot_led, sizeof(g_cfg.boot_led), "comet");
    snprintf(g_cfg.lcd_profile, sizeof(g_cfg.lcd_profile), "vivid");
    g_cfg.lcd_vrh = 0x23;
    g_cfg.lcd_mhz = 40;     /* 80 corrupts pixels over the jumper wires (tested 2026-11-29) */
    g_cfg.lcd_hz = 119;
    g_cfg.lcd_vcomh = 0x3E;
    g_cfg.lcd_vcoml = 0x28;
    g_cfg.lcd_voff = 0x06;
    g_cfg.bl_day = 100;
    g_cfg.bl_night = 25;
    g_cfg.lcd_sat = 100;
    g_cfg.lcd_gamma = 100;  /* the other picture settings default to 0 */
    g_cfg.quiet_enabled = true;

    for (int i = 0; i < 12; i++) {
        g_cfg.slide_order[i] = i + 1;
        /* app-fed slides (focus, pc, cards) only join the rotation while
         * they have data, so they can all start enabled */
        g_cfg.slide_enabled[i] = 1;
        g_cfg.slide_dwell_s[i] = i == 0 ? 15 : (i == 1 ? 6 : 5);
    }

    config_led_defaults(&g_cfg);

    snprintf(g_cfg.quiet_start, sizeof(g_cfg.quiet_start), "23:00");
    snprintf(g_cfg.quiet_end, sizeof(g_cfg.quiet_end), "07:00");

    g_cfg.near_radius_km = 300;
    g_cfg.near_min_mag = 3.5f;
    g_cfg.global_min_mag = 6.0f;

    g_cfg.quake_interrupt_min_mag_x10 = 40;
    g_cfg.quake_interrupt_radius_km = 500;
    g_cfg.quake_interrupt_age_min = 15;
    g_cfg.quake_interrupt_hold_s = 60;

    g_cfg.cover_blur = true;
}

/* ---- NVS helpers --------------------------------------------------------- */

static void load_str(nvs_handle_t h, const char *key, char *dst, size_t len)
{
    size_t sz = len;
    if (nvs_get_str(h, key, dst, &sz) != ESP_OK) {
        /* keep default */
    }
}

static void load_i32(nvs_handle_t h, const char *key, int *dst)
{
    int32_t v;
    if (nvs_get_i32(h, key, &v) == ESP_OK) {
        *dst = v;
    }
}

static void load_u32(nvs_handle_t h, const char *key, uint32_t *dst)
{
    uint32_t v;
    if (nvs_get_u32(h, key, &v) == ESP_OK) {
        *dst = v;
    }
}

static void save_str(nvs_handle_t h, const char *key, const char *val)
{
    nvs_set_str(h, key, val);
}

static void save_i32(nvs_handle_t h, const char *key, int val)
{
    nvs_set_i32(h, key, val);
}

static int float_to_x100(float f)
{
    return (int)(f * 100.0f + (f >= 0 ? 0.5f : -0.5f));
}

static float x100_to_float(int v)
{
    return (float)v / 100.0f;
}

static void load_config(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        ESP_LOGW(TAG, "no config namespace, using defaults");
        return;
    }

    uint32_t ver = 0;
    if (nvs_get_u32(h, "ver", &ver) != ESP_OK) {
        nvs_close(h);
        return;
    }

    load_str(h, "wifi_ssid", g_cfg.wifi_ssid, sizeof(g_cfg.wifi_ssid));
    load_str(h, "wifi_pass", g_cfg.wifi_pass, sizeof(g_cfg.wifi_pass));
    load_str(h, "api_token", g_cfg.api_token, sizeof(g_cfg.api_token));
    load_str(h, "hostname", g_cfg.hostname, sizeof(g_cfg.hostname));
    load_str(h, "lastfm_user", g_cfg.lastfm_user, sizeof(g_cfg.lastfm_user));
    load_str(h, "lastfm_key", g_cfg.lastfm_key, sizeof(g_cfg.lastfm_key));

    int lat100 = float_to_x100(g_cfg.home_lat);
    int lon100 = float_to_x100(g_cfg.home_lon);
    load_str(h, "city", g_cfg.city, sizeof(g_cfg.city));
    load_str(h, "boot_text", g_cfg.boot_text, sizeof(g_cfg.boot_text));
    load_str(h, "boot_sub", g_cfg.boot_sub, sizeof(g_cfg.boot_sub));
    load_str(h, "boot_icon", g_cfg.boot_icon, sizeof(g_cfg.boot_icon));
    load_i32(h, "boot_bg", &g_cfg.boot_bg);
    load_i32(h, "boot_fg", &g_cfg.boot_fg);
    {
        int32_t mh = 0;
        if (nvs_get_i32(h, "music_hold", &mh) == ESP_OK) g_cfg.music_hold = mh != 0;
        load_i32(h, "wall_rotate", &g_cfg.wall_rotate_min);
        int32_t pr = 0;
        size_t tl = 0;
        if (nvs_get_i32(h, "paired", &pr) == ESP_OK) {
            g_cfg.paired = pr != 0;
        } else {
            /* set up before Pair Mode existed: a phone already has the token */
            g_cfg.paired = nvs_get_str(h, "api_token", NULL, &tl) == ESP_OK;
        }
        if (nvs_get_i32(h, "pair_offer", &pr) == ESP_OK) g_cfg.pair_offered = pr != 0;
        load_i32(h, "utc_offset", &g_cfg.utc_offset_s);
    }
    load_i32(h, "home_lat", &lat100);
    load_i32(h, "home_lon", &lon100);
    g_cfg.home_lat = x100_to_float(lat100);
    g_cfg.home_lon = x100_to_float(lon100);

    load_i32(h, "wx_poll_s", &g_cfg.wx_poll_s);
    load_i32(h, "aqi_poll_s", &g_cfg.aqi_poll_s);
    load_i32(h, "usgs_poll_s", &g_cfg.usgs_poll_s);
    load_i32(h, "presence_s", &g_cfg.app_presence_timeout_s);
    load_i32(h, "offline_reboot_s", &g_cfg.offline_reboot_threshold_s);

    for (int i = 0; i < 12; i++) {
        char key[24];
        snprintf(key, sizeof(key), "s_order_%d", i);
        load_i32(h, key, &g_cfg.slide_order[i]);
        snprintf(key, sizeof(key), "s_en_%d", i);
        load_i32(h, key, &g_cfg.slide_enabled[i]);
        snprintf(key, sizeof(key), "s_dwell_%d", i);
        load_i32(h, key, &g_cfg.slide_dwell_s[i]);
    }

    load_str(h, "led_mode", g_cfg.led_mode, sizeof(g_cfg.led_mode));
    if (!led_effect_valid(g_cfg.led_mode)) {
        snprintf(g_cfg.led_mode, sizeof(g_cfg.led_mode), "colorloop");   /* from the old WLED list */
    }
    load_str(h, "led_palette", g_cfg.led_palette, sizeof(g_cfg.led_palette));
    load_i32(h, "led_speed", &g_cfg.led_speed);
    load_i32(h, "led_intensity", &g_cfg.led_intensity);
    load_i32(h, "led_color", &g_cfg.led_color);
    load_i32(h, "led_max_ma", &g_cfg.led_max_ma);
    load_str(h, "quiet_start", g_cfg.quiet_start, sizeof(g_cfg.quiet_start));
    load_str(h, "quiet_end", g_cfg.quiet_end, sizeof(g_cfg.quiet_end));

    load_i32(h, "near_radius", &g_cfg.near_radius_km);
    int nmin = float_to_x100(g_cfg.near_min_mag);
    int gmin = float_to_x100(g_cfg.global_min_mag);
    load_i32(h, "near_min", &nmin);
    load_i32(h, "global_min", &gmin);
    g_cfg.near_min_mag = x100_to_float(nmin);
    g_cfg.global_min_mag = x100_to_float(gmin);

    load_i32(h, "q_int_mag", &g_cfg.quake_interrupt_min_mag_x10);
    load_i32(h, "q_int_rad", &g_cfg.quake_interrupt_radius_km);
    load_i32(h, "q_int_age", &g_cfg.quake_interrupt_age_min);
    load_i32(h, "q_int_hold", &g_cfg.quake_interrupt_hold_s);

    uint32_t blur = g_cfg.cover_blur ? 1 : 0;
    load_u32(h, "cover_blur", &blur);
    g_cfg.cover_blur = blur != 0;

    load_i32(h, "wallpaper_index", &g_cfg.wallpaper_index);
    load_i32(h, "accent_rgb", &g_cfg.accent_rgb);
    g_cfg.accent_rgb &= 0xFFFFFF;
    {
        uint32_t aa = g_cfg.accent_auto ? 1 : 0;
        load_u32(h, "accent_auto", &aa);
        g_cfg.accent_auto = aa != 0;
    }
    load_str(h, "boot_led", g_cfg.boot_led, sizeof(g_cfg.boot_led));
    load_str(h, "lcd_profile", g_cfg.lcd_profile, sizeof(g_cfg.lcd_profile));
    load_i32(h, "lcd_vrh", &g_cfg.lcd_vrh);
    load_i32(h, "lcd_mhz", &g_cfg.lcd_mhz);
    load_i32(h, "lcd_hz", &g_cfg.lcd_hz);
    load_i32(h, "lcd_vcomh", &g_cfg.lcd_vcomh);
    load_i32(h, "lcd_vcoml", &g_cfg.lcd_vcoml);
    load_i32(h, "lcd_voff", &g_cfg.lcd_voff);
    load_i32(h, "bl_day", &g_cfg.bl_day);
    load_i32(h, "bl_night", &g_cfg.bl_night);
    load_i32(h, "lcd_sat", &g_cfg.lcd_sat);
    if (g_cfg.lcd_sat < 0 || g_cfg.lcd_sat > 200) g_cfg.lcd_sat = 100;
    {
        /* picture pipeline; NVS keys are the config names (<= 15 chars) */
        static const struct { const char *key; size_t off; int lo, hi, def; } pic[] = {
            { "lcd_exposure",   offsetof(app_config_t, lcd_exposure),   -100, 100, 0 },
            { "lcd_contrast",   offsetof(app_config_t, lcd_contrast),   -100, 100, 0 },
            { "lcd_gamma",      offsetof(app_config_t, lcd_gamma),        50, 200, 100 },
            { "lcd_highlights", offsetof(app_config_t, lcd_highlights), -100, 100, 0 },
            { "lcd_shadows",    offsetof(app_config_t, lcd_shadows),    -100, 100, 0 },
            { "lcd_warmth",     offsetof(app_config_t, lcd_warmth),     -100, 100, 0 },
            { "lcd_tint",       offsetof(app_config_t, lcd_tint),       -100, 100, 0 },
            { "lcd_vibrance",   offsetof(app_config_t, lcd_vibrance),   -100, 100, 0 },
            { "lcd_sharpen",    offsetof(app_config_t, lcd_sharpen),       0, 100, 0 },
        };
        for (size_t k = 0; k < sizeof(pic) / sizeof(pic[0]); k++) {
            int *v = (int *)((char *)&g_cfg + pic[k].off);
            load_i32(h, pic[k].key, v);
            if (*v < pic[k].lo || *v > pic[k].hi) *v = pic[k].def;
        }
    }
    {
        int32_t qo = 1;
        if (nvs_get_i32(h, "quiet_on", &qo) == ESP_OK) g_cfg.quiet_enabled = qo != 0;
    }
    if (!led_boot_mode_valid(g_cfg.boot_led)) {
        snprintf(g_cfg.boot_led, sizeof(g_cfg.boot_led), "comet");
    }
    if (g_cfg.wallpaper_index < 0 || g_cfg.wallpaper_index >= wallpaper_count()) {
        g_cfg.wallpaper_index = 0;
    }

    nvs_close(h);

    if (ver != CFG_VERSION) {
        ESP_LOGW(TAG, "config version %lu -> %lu", (unsigned long)ver, (unsigned long)CFG_VERSION);
    }
}

void config_new_token(void)
{
    make_token(g_cfg.api_token, sizeof(g_cfg.api_token));
    config_save();
}

void config_save(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_open failed: %s", esp_err_to_name(err));
        return;
    }

    nvs_set_u32(h, "ver", CFG_VERSION);
    save_str(h, "wifi_ssid", g_cfg.wifi_ssid);
    save_str(h, "wifi_pass", g_cfg.wifi_pass);
    save_str(h, "api_token", g_cfg.api_token);
    save_str(h, "hostname", g_cfg.hostname);
    save_str(h, "lastfm_user", g_cfg.lastfm_user);
    save_str(h, "lastfm_key", g_cfg.lastfm_key);

    save_str(h, "city", g_cfg.city);
    save_str(h, "boot_text", g_cfg.boot_text);
    save_str(h, "boot_sub", g_cfg.boot_sub);
    save_str(h, "boot_icon", g_cfg.boot_icon);
    save_i32(h, "boot_bg", g_cfg.boot_bg);
    save_i32(h, "boot_fg", g_cfg.boot_fg);
    save_i32(h, "music_hold", g_cfg.music_hold ? 1 : 0);
    save_i32(h, "wall_rotate", g_cfg.wall_rotate_min);
    save_i32(h, "paired", g_cfg.paired ? 1 : 0);
    save_i32(h, "pair_offer", g_cfg.pair_offered ? 1 : 0);
    save_i32(h, "utc_offset", g_cfg.utc_offset_s);
    save_i32(h, "home_lat", float_to_x100(g_cfg.home_lat));
    save_i32(h, "home_lon", float_to_x100(g_cfg.home_lon));

    save_i32(h, "wx_poll_s", g_cfg.wx_poll_s);
    save_i32(h, "aqi_poll_s", g_cfg.aqi_poll_s);
    save_i32(h, "usgs_poll_s", g_cfg.usgs_poll_s);
    save_i32(h, "presence_s", g_cfg.app_presence_timeout_s);
    save_i32(h, "offline_reboot_s", g_cfg.offline_reboot_threshold_s);

    for (int i = 0; i < 12; i++) {
        char key[24];
        snprintf(key, sizeof(key), "s_order_%d", i);
        save_i32(h, key, g_cfg.slide_order[i]);
        snprintf(key, sizeof(key), "s_en_%d", i);
        save_i32(h, key, g_cfg.slide_enabled[i]);
        snprintf(key, sizeof(key), "s_dwell_%d", i);
        save_i32(h, key, g_cfg.slide_dwell_s[i]);
    }

    save_str(h, "led_mode", g_cfg.led_mode);
    save_str(h, "led_palette", g_cfg.led_palette);
    save_i32(h, "led_speed", g_cfg.led_speed);
    save_i32(h, "led_intensity", g_cfg.led_intensity);
    save_i32(h, "led_color", g_cfg.led_color);
    save_i32(h, "led_max_ma", g_cfg.led_max_ma);
    save_str(h, "quiet_start", g_cfg.quiet_start);
    save_str(h, "quiet_end", g_cfg.quiet_end);

    save_i32(h, "near_radius", g_cfg.near_radius_km);
    save_i32(h, "near_min", float_to_x100(g_cfg.near_min_mag));
    save_i32(h, "global_min", float_to_x100(g_cfg.global_min_mag));

    save_i32(h, "q_int_mag", g_cfg.quake_interrupt_min_mag_x10);
    save_i32(h, "q_int_rad", g_cfg.quake_interrupt_radius_km);
    save_i32(h, "q_int_age", g_cfg.quake_interrupt_age_min);
    save_i32(h, "q_int_hold", g_cfg.quake_interrupt_hold_s);
    nvs_set_u32(h, "cover_blur", g_cfg.cover_blur ? 1 : 0);
    save_i32(h, "wallpaper_index", g_cfg.wallpaper_index);
    save_i32(h, "accent_rgb", g_cfg.accent_rgb);
    nvs_set_u32(h, "accent_auto", g_cfg.accent_auto ? 1 : 0);
    save_str(h, "boot_led", g_cfg.boot_led);
    save_str(h, "lcd_profile", g_cfg.lcd_profile);
    save_i32(h, "lcd_vrh", g_cfg.lcd_vrh);
    save_i32(h, "lcd_mhz", g_cfg.lcd_mhz);
    save_i32(h, "lcd_hz", g_cfg.lcd_hz);
    save_i32(h, "lcd_vcomh", g_cfg.lcd_vcomh);
    save_i32(h, "lcd_vcoml", g_cfg.lcd_vcoml);
    save_i32(h, "lcd_voff", g_cfg.lcd_voff);
    save_i32(h, "bl_day", g_cfg.bl_day);
    save_i32(h, "bl_night", g_cfg.bl_night);
    save_i32(h, "lcd_sat", g_cfg.lcd_sat);
    save_i32(h, "lcd_exposure", g_cfg.lcd_exposure);
    save_i32(h, "lcd_contrast", g_cfg.lcd_contrast);
    save_i32(h, "lcd_gamma", g_cfg.lcd_gamma);
    save_i32(h, "lcd_highlights", g_cfg.lcd_highlights);
    save_i32(h, "lcd_shadows", g_cfg.lcd_shadows);
    save_i32(h, "lcd_warmth", g_cfg.lcd_warmth);
    save_i32(h, "lcd_tint", g_cfg.lcd_tint);
    save_i32(h, "lcd_vibrance", g_cfg.lcd_vibrance);
    save_i32(h, "lcd_sharpen", g_cfg.lcd_sharpen);
    save_i32(h, "quiet_on", g_cfg.quiet_enabled ? 1 : 0);

    err = nvs_commit(h);
    nvs_close(h);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_commit failed: %s", esp_err_to_name(err));
    }
}

void config_init(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);

    set_defaults();
    load_config();

    if (g_cfg.api_token[0] == '\0') {
        make_token(g_cfg.api_token, sizeof(g_cfg.api_token));
    }

    config_save();
    /* no network name, coordinates or token in the log: the serial port is
     * readable by anyone holding the clock */
    ESP_LOGI(TAG, "cfg host=%s.local, wifi %s, token %s", g_cfg.hostname,
             g_cfg.wifi_ssid[0] ? "set" : "not set", g_cfg.api_token[0] ? "set" : "not set");
}

/* ---- JSON ---------------------------------------------------------------- */

void config_to_json(cJSON *root)
{
    cJSON_AddStringToObject(root, "led_mode", g_cfg.led_mode);
    cJSON_AddStringToObject(root, "led_palette", g_cfg.led_palette);
    cJSON_AddNumberToObject(root, "led_speed", g_cfg.led_speed);
    cJSON_AddNumberToObject(root, "led_intensity", g_cfg.led_intensity);
    {
        char hex[8];
        snprintf(hex, sizeof(hex), "#%06X", (unsigned)(g_cfg.led_color & 0xFFFFFF));
        cJSON_AddStringToObject(root, "led_color", hex);
    }
    cJSON_AddNumberToObject(root, "led_max_ma", g_cfg.led_max_ma);
    cJSON_AddStringToObject(root, "quiet_start", g_cfg.quiet_start);
    cJSON_AddStringToObject(root, "quiet_end", g_cfg.quiet_end);
    cJSON_AddBoolToObject(root, "quiet_enabled", g_cfg.quiet_enabled);
    cJSON_AddNumberToObject(root, "near_radius_km", g_cfg.near_radius_km);
    cJSON_AddNumberToObject(root, "near_min_mag", g_cfg.near_min_mag);
    cJSON_AddNumberToObject(root, "global_min_mag", g_cfg.global_min_mag);
    cJSON_AddNumberToObject(root, "quake_interrupt_min_mag", g_cfg.quake_interrupt_min_mag_x10 / 10.0);
    cJSON_AddNumberToObject(root, "quake_interrupt_radius_km", g_cfg.quake_interrupt_radius_km);
    cJSON_AddNumberToObject(root, "quake_interrupt_age_min", g_cfg.quake_interrupt_age_min);
    cJSON_AddNumberToObject(root, "quake_interrupt_hold_s", g_cfg.quake_interrupt_hold_s);
    cJSON_AddNumberToObject(root, "wx_poll_s", g_cfg.wx_poll_s);
    cJSON_AddNumberToObject(root, "aqi_poll_s", g_cfg.aqi_poll_s);
    cJSON_AddNumberToObject(root, "usgs_poll_s", g_cfg.usgs_poll_s);
    cJSON_AddStringToObject(root, "hostname", g_cfg.hostname);
    cJSON_AddStringToObject(root, "lastfm_user", g_cfg.lastfm_user);
    cJSON_AddStringToObject(root, "lastfm_key", g_cfg.lastfm_key);
    cJSON_AddNumberToObject(root, "home_lat", g_cfg.home_lat);
    cJSON_AddNumberToObject(root, "home_lon", g_cfg.home_lon);
    cJSON_AddNumberToObject(root, "wallpaper_index", g_cfg.wallpaper_index);
    {
        char hex[8];
        snprintf(hex, sizeof(hex), "#%06X", (unsigned)(g_cfg.accent_rgb & 0xFFFFFF));
        cJSON_AddStringToObject(root, "accent", hex);
        cJSON_AddBoolToObject(root, "accent_auto", g_cfg.accent_auto);
    }
    cJSON_AddStringToObject(root, "boot_led", g_cfg.boot_led);
    cJSON_AddStringToObject(root, "lcd_profile", g_cfg.lcd_profile);
    cJSON_AddStringToObject(root, "city", g_cfg.city);
    {
        char hex[8];
        cJSON_AddStringToObject(root, "boot_text", g_cfg.boot_text);
        cJSON_AddStringToObject(root, "boot_sub", g_cfg.boot_sub);
        cJSON_AddStringToObject(root, "boot_icon", g_cfg.boot_icon);
        const char *bg = g_cfg.boot_bg == BOOT_BG_ACCENT ? "accent" :
                         g_cfg.boot_bg == BOOT_BG_WALLPAPER ? "wallpaper" :
                         g_cfg.boot_bg < 0 ? "black" : NULL;
        if (!bg) {
            snprintf(hex, sizeof(hex), "#%06X", (unsigned)(g_cfg.boot_bg & 0xFFFFFF));
            bg = hex;
        }
        cJSON_AddStringToObject(root, "boot_bg", bg);
        char fg[8];
        snprintf(fg, sizeof(fg), "#%06X", (unsigned)(g_cfg.boot_fg & 0xFFFFFF));
        cJSON_AddStringToObject(root, "boot_fg", fg);
        cJSON_AddBoolToObject(root, "music_hold", g_cfg.music_hold);
        cJSON_AddNumberToObject(root, "wall_rotate_min", g_cfg.wall_rotate_min);
    }
    cJSON_AddNumberToObject(root, "lcd_vrh", g_cfg.lcd_vrh);
    cJSON_AddNumberToObject(root, "lcd_mhz", g_cfg.lcd_mhz);
    cJSON_AddNumberToObject(root, "lcd_hz", g_cfg.lcd_hz);
    cJSON_AddNumberToObject(root, "lcd_vcomh", g_cfg.lcd_vcomh);
    cJSON_AddNumberToObject(root, "lcd_vcoml", g_cfg.lcd_vcoml);
    cJSON_AddNumberToObject(root, "lcd_voff", g_cfg.lcd_voff);
    cJSON_AddNumberToObject(root, "bl_day", g_cfg.bl_day);
    cJSON_AddNumberToObject(root, "bl_night", g_cfg.bl_night);
    cJSON_AddNumberToObject(root, "lcd_sat", g_cfg.lcd_sat);
    cJSON_AddNumberToObject(root, "lcd_exposure", g_cfg.lcd_exposure);
    cJSON_AddNumberToObject(root, "lcd_contrast", g_cfg.lcd_contrast);
    cJSON_AddNumberToObject(root, "lcd_gamma", g_cfg.lcd_gamma);
    cJSON_AddNumberToObject(root, "lcd_highlights", g_cfg.lcd_highlights);
    cJSON_AddNumberToObject(root, "lcd_shadows", g_cfg.lcd_shadows);
    cJSON_AddNumberToObject(root, "lcd_warmth", g_cfg.lcd_warmth);
    cJSON_AddNumberToObject(root, "lcd_tint", g_cfg.lcd_tint);
    cJSON_AddNumberToObject(root, "lcd_vibrance", g_cfg.lcd_vibrance);
    cJSON_AddNumberToObject(root, "lcd_sharpen", g_cfg.lcd_sharpen);

    cJSON *names = cJSON_AddArrayToObject(root, "wallpaper_names");
    for (int i = 0; i < wallpaper_count(); i++) {
        cJSON_AddItemToArray(names, cJSON_CreateString(wallpaper_name(i)));
    }

    cJSON *order = cJSON_AddArrayToObject(root, "slide_order");
    cJSON *en = cJSON_AddArrayToObject(root, "slide_enabled");
    cJSON *dwell = cJSON_AddObjectToObject(root, "slide_dwell_s");
    for (int i = 0; i < 12; i++) {
        /* The app treats both arrays as lists of slide IDs, not a 12-slot
         * flag vector. Emitting the flags made it read back [1,1,1,1,0,...]
         * and save [0,1], which the validator rejected as "slide id out of
         * range" on every config PUT (including LED changes). */
        if (g_cfg.slide_order[i] >= 1) {
            cJSON_AddItemToArray(order, cJSON_CreateNumber(g_cfg.slide_order[i]));
        }
        if (g_cfg.slide_enabled[i]) {
            cJSON_AddItemToArray(en, cJSON_CreateNumber(i + 1));
        }
        char k[4];
        snprintf(k, sizeof(k), "%d", i + 1);
        cJSON_AddNumberToObject(dwell, k, g_cfg.slide_dwell_s[i]);
    }
}

static bool read_int_array(const cJSON *arr, int *out, int max, char *err, size_t errlen)
{
    if (!cJSON_IsArray(arr)) {
        snprintf(err, errlen, "expected array");
        return false;
    }
    int n = cJSON_GetArraySize(arr);
    if (n > max) {
        snprintf(err, errlen, "too many entries");
        return false;
    }
    for (int i = 0; i < n; i++) {
        const cJSON *it = cJSON_GetArrayItem(arr, i);
        if (!cJSON_IsNumber(it)) {
            snprintf(err, errlen, "non-numeric entry");
            return false;
        }
        int v = it->valueint;
        /* 0 means "unused slot" in slide_order and "disabled" in older
         * clients; accept it and skip it instead of failing the whole PUT. */
        if (v < 0 || v > SLIDE_COUNT) {
            snprintf(err, errlen, "slide id out of range");
            return false;
        }
        out[i] = v;
    }
    return true;
}

bool config_apply_json(const cJSON *root, char *err, size_t errlen)
{
    app_config_t next = g_cfg;
    const cJSON *it;

    if ((it = cJSON_GetObjectItem(root, "lastfm_user")) && cJSON_IsString(it)) {
        snprintf(next.lastfm_user, sizeof(next.lastfm_user), "%s", it->valuestring);
    }
    if ((it = cJSON_GetObjectItem(root, "lastfm_key")) && cJSON_IsString(it)) {
        snprintf(next.lastfm_key, sizeof(next.lastfm_key), "%s", it->valuestring);
    }

    if ((it = cJSON_GetObjectItem(root, "slide_order"))) {
        int tmp[12];
        memset(tmp, 0, sizeof(tmp));
        if (!read_int_array(it, tmp, 12, err, errlen)) {
            return false;
        }
        int n = cJSON_GetArraySize(it);
        for (int i = 0; i < 12; i++) {
            next.slide_order[i] = i < n ? tmp[i] : 0;
        }
    }

    if ((it = cJSON_GetObjectItem(root, "slide_enabled"))) {
        int tmp[12];
        memset(tmp, 0, sizeof(tmp));
        if (!read_int_array(it, tmp, 12, err, errlen)) {
            return false;
        }
        for (int i = 0; i < 12; i++) {
            next.slide_enabled[i] = 0;
        }
        int n = cJSON_GetArraySize(it);
        for (int i = 0; i < n; i++) {
            if (tmp[i] >= 1) {
                next.slide_enabled[tmp[i] - 1] = 1;
            }
        }
    }

    if ((it = cJSON_GetObjectItem(root, "slide_dwell_s"))) {
        if (!cJSON_IsObject(it)) {
            snprintf(err, errlen, "slide_dwell_s must be an object");
            return false;
        }
        const cJSON *child = NULL;
        cJSON_ArrayForEach(child, it) {
            int id = atoi(child->string);
            if (id < 1 || id > 12 || !cJSON_IsNumber(child)) {
                snprintf(err, errlen, "bad dwell entry");
                return false;
            }
            int v = child->valueint;
            if (v < 3 || v > 120) {
                snprintf(err, errlen, "dwell must be 3..120 s");
                return false;
            }
            next.slide_dwell_s[id - 1] = v;
        }
    }

    if ((it = cJSON_GetObjectItem(root, "led_mode"))) {
        if (!cJSON_IsString(it) || !led_effect_valid(it->valuestring)) {
            snprintf(err, errlen, "unknown led_mode");
            return false;
        }
        snprintf(next.led_mode, sizeof(next.led_mode), "%s", it->valuestring);
    }
    if ((it = cJSON_GetObjectItem(root, "led_palette"))) {
        if (!cJSON_IsString(it) || !str_in_list(it->valuestring, k_palettes, 6)) {
            snprintf(err, errlen, "unknown led_palette");
            return false;
        }
        snprintf(next.led_palette, sizeof(next.led_palette), "%s", it->valuestring);
    }
    if ((it = cJSON_GetObjectItem(root, "led_color"))) {
        const char *v = cJSON_IsString(it) ? it->valuestring : "";
        char *end = NULL;
        long rgb = (v[0] == '#') ? strtol(v + 1, &end, 16) : -1;
        if (rgb < 0 || rgb > 0xFFFFFF || !end || *end || strlen(v) != 7) {
            snprintf(err, errlen, "led_color: #RRGGBB");
            return false;
        }
        next.led_color = (int)rgb;
    }
    if ((it = cJSON_GetObjectItem(root, "led_speed"))) {
        int v = it->valueint;
        if (!cJSON_IsNumber(it) || v < 0 || v > 255) {
            snprintf(err, errlen, "led_speed 0..255");
            return false;
        }
        next.led_speed = v;
    }
    if ((it = cJSON_GetObjectItem(root, "led_intensity"))) {
        int v = it->valueint;
        if (!cJSON_IsNumber(it) || v < 0 || v > 255) {
            snprintf(err, errlen, "led_intensity 0..255");
            return false;
        }
        next.led_intensity = v;
    }
    if ((it = cJSON_GetObjectItem(root, "led_max_ma"))) {
        int v = it->valueint;
        /* 420 = 7 LEDs x 60 mA, full white: the most the ring can draw */
        if (!cJSON_IsNumber(it) || v < 20 || v > 420) {
            snprintf(err, errlen, "led_max_ma 20..420");
            return false;
        }
        next.led_max_ma = v;
    }
    if ((it = cJSON_GetObjectItem(root, "quiet_start"))) {
        if (!cJSON_IsString(it) || config_parse_hhmm(it->valuestring) < 0) {
            snprintf(err, errlen, "quiet_start HH:MM");
            return false;
        }
        snprintf(next.quiet_start, sizeof(next.quiet_start), "%s", it->valuestring);
    }
    if ((it = cJSON_GetObjectItem(root, "quiet_end"))) {
        if (!cJSON_IsString(it) || config_parse_hhmm(it->valuestring) < 0) {
            snprintf(err, errlen, "quiet_end HH:MM");
            return false;
        }
        snprintf(next.quiet_end, sizeof(next.quiet_end), "%s", it->valuestring);
    }
    if ((it = cJSON_GetObjectItem(root, "near_radius_km"))) {
        if (!cJSON_IsNumber(it) || it->valueint < 1 || it->valueint > 20000) {
            snprintf(err, errlen, "near_radius_km 1..20000");
            return false;
        }
        next.near_radius_km = it->valueint;
    }
    if ((it = cJSON_GetObjectItem(root, "near_min_mag"))) {
        if (!cJSON_IsNumber(it) || it->valuedouble < 0 || it->valuedouble > 10) {
            snprintf(err, errlen, "near_min_mag 0..10");
            return false;
        }
        next.near_min_mag = (float)it->valuedouble;
    }
    if ((it = cJSON_GetObjectItem(root, "global_min_mag"))) {
        if (!cJSON_IsNumber(it) || it->valuedouble < 0 || it->valuedouble > 10) {
            snprintf(err, errlen, "global_min_mag 0..10");
            return false;
        }
        next.global_min_mag = (float)it->valuedouble;
    }
    if ((it = cJSON_GetObjectItem(root, "quake_interrupt_min_mag"))) {
        if (!cJSON_IsNumber(it) || it->valuedouble < 0 || it->valuedouble > 10) {
            snprintf(err, errlen, "quake_interrupt_min_mag 0..10");
            return false;
        }
        next.quake_interrupt_min_mag_x10 = (int)(it->valuedouble * 10 + 0.5);
    }
    if ((it = cJSON_GetObjectItem(root, "quake_interrupt_radius_km"))) {
        if (!cJSON_IsNumber(it) || it->valueint < 1 || it->valueint > 20000) {
            snprintf(err, errlen, "quake_interrupt_radius_km 1..20000");
            return false;
        }
        next.quake_interrupt_radius_km = it->valueint;
    }
    if ((it = cJSON_GetObjectItem(root, "quake_interrupt_age_min"))) {
        if (!cJSON_IsNumber(it) || it->valueint < 1 || it->valueint > 1440) {
            snprintf(err, errlen, "quake_interrupt_age_min 1..1440");
            return false;
        }
        next.quake_interrupt_age_min = it->valueint;
    }
    if ((it = cJSON_GetObjectItem(root, "quake_interrupt_hold_s"))) {
        if (!cJSON_IsNumber(it) || it->valueint < 5 || it->valueint > 600) {
            snprintf(err, errlen, "quake_interrupt_hold_s 5..600");
            return false;
        }
        next.quake_interrupt_hold_s = it->valueint;
    }
    if ((it = cJSON_GetObjectItem(root, "wx_poll_s"))) {
        if (!cJSON_IsNumber(it) || it->valueint < 60 || it->valueint > 86400) {
            snprintf(err, errlen, "wx_poll_s 60..86400");
            return false;
        }
        next.wx_poll_s = it->valueint;
    }
    if ((it = cJSON_GetObjectItem(root, "aqi_poll_s"))) {
        if (!cJSON_IsNumber(it) || it->valueint < 60 || it->valueint > 86400) {
            snprintf(err, errlen, "aqi_poll_s 60..86400");
            return false;
        }
        next.aqi_poll_s = it->valueint;
    }
    if ((it = cJSON_GetObjectItem(root, "usgs_poll_s"))) {
        if (!cJSON_IsNumber(it) || it->valueint < 60 || it->valueint > 86400) {
            snprintf(err, errlen, "usgs_poll_s 60..86400");
            return false;
        }
        next.usgs_poll_s = it->valueint;
    }
    if ((it = cJSON_GetObjectItem(root, "wallpaper_index"))) {
        if (!cJSON_IsNumber(it) || it->valueint < 0 ||
            it->valueint >= wallpaper_count()) {
            snprintf(err, errlen, "wallpaper_index out of range");
            return false;
        }
        next.wallpaper_index = it->valueint;
    }

    /* boot screen */
    if ((it = cJSON_GetObjectItem(root, "boot_text"))) {
        if (!cJSON_IsString(it) || !it->valuestring[0] || strlen(it->valuestring) >= sizeof(next.boot_text)) {
            snprintf(err, errlen, "boot_text 1..15 bytes");
            return false;
        }
        snprintf(next.boot_text, sizeof(next.boot_text), "%s", it->valuestring);
    }
    if ((it = cJSON_GetObjectItem(root, "boot_sub"))) {
        if (!cJSON_IsString(it) || strlen(it->valuestring) >= sizeof(next.boot_sub)) {
            snprintf(err, errlen, "boot_sub 0..23 bytes");
            return false;
        }
        snprintf(next.boot_sub, sizeof(next.boot_sub), "%s", it->valuestring);
    }
    if ((it = cJSON_GetObjectItem(root, "boot_icon"))) {
        static const char *const ok[] = { "clock", "none", "logo", "\u2600", "\u2601", "\u2602", "\u2603",
                                          "\u2608", "\u2614", "\u263D", "\u263E", "\u2665", "\u266A",
                                          "\u26A1", "\u2744" };
        bool found = false;
        for (size_t i = 0; cJSON_IsString(it) && i < sizeof(ok) / sizeof(ok[0]); i++) {
            found |= strcmp(it->valuestring, ok[i]) == 0;
        }
        if (!found) {
            snprintf(err, errlen, "boot_icon: clock, none, logo or one of the 12 icons");
            return false;
        }
        snprintf(next.boot_icon, sizeof(next.boot_icon), "%s", it->valuestring);
    }
    if ((it = cJSON_GetObjectItem(root, "boot_bg"))) {
        const char *v = cJSON_IsString(it) ? it->valuestring : "";
        char *end = NULL;
        if (!strcmp(v, "black")) {
            next.boot_bg = BOOT_BG_BLACK;
        } else if (!strcmp(v, "accent")) {
            next.boot_bg = BOOT_BG_ACCENT;
        } else if (!strcmp(v, "wallpaper")) {
            next.boot_bg = BOOT_BG_WALLPAPER;
        } else {
            long rgb = (v[0] == '#' && strlen(v) == 7) ? strtol(v + 1, &end, 16) : -1;
            if (rgb < 0 || !end || *end) {
                snprintf(err, errlen, "boot_bg: black, accent, wallpaper or #RRGGBB");
                return false;
            }
            next.boot_bg = (int)rgb;
        }
    }
    if ((it = cJSON_GetObjectItem(root, "wall_rotate_min"))) {
        if (!cJSON_IsNumber(it) || it->valueint < 0 || it->valueint > 1440) {
            snprintf(err, errlen, "wall_rotate_min: 0 (off) .. 1440");
            return false;
        }
        next.wall_rotate_min = it->valueint;
    }
    if ((it = cJSON_GetObjectItem(root, "quiet_enabled"))) {
        if (!cJSON_IsBool(it)) {
            snprintf(err, errlen, "quiet_enabled must be true/false");
            return false;
        }
        next.quiet_enabled = cJSON_IsTrue(it);
    }
    if ((it = cJSON_GetObjectItem(root, "music_hold"))) {
        if (!cJSON_IsBool(it)) {
            snprintf(err, errlen, "music_hold must be true/false");
            return false;
        }
        next.music_hold = cJSON_IsTrue(it);
    }
    if ((it = cJSON_GetObjectItem(root, "boot_fg"))) {
        const char *v = cJSON_IsString(it) ? it->valuestring : "";
        char *end = NULL;
        long rgb = (v[0] == '#' && strlen(v) == 7) ? strtol(v + 1, &end, 16) : -1;
        if (rgb < 0 || !end || *end) {
            snprintf(err, errlen, "boot_fg must be #RRGGBB");
            return false;
        }
        next.boot_fg = (int)rgb;
    }

    if ((it = cJSON_GetObjectItem(root, "accent"))) {
        const char *v = cJSON_IsString(it) ? it->valuestring : NULL;
        char *end = NULL;
        long rgb = (v && v[0] == '#' && strlen(v) == 7) ? strtol(v + 1, &end, 16) : -1;
        if (rgb < 0 || !end || *end) {
            snprintf(err, errlen, "accent must be #RRGGBB");
            return false;
        }
        next.accent_rgb = (int)rgb;
        next.accent_auto = false;          /* a manual pick wins over the wallpaper */
    }
    if ((it = cJSON_GetObjectItem(root, "accent_auto"))) {
        if (!cJSON_IsBool(it)) {
            snprintf(err, errlen, "accent_auto must be true/false");
            return false;
        }
        next.accent_auto = cJSON_IsTrue(it);
    }
    if ((it = cJSON_GetObjectItem(root, "boot_led"))) {
        if (!cJSON_IsString(it) || !led_boot_mode_valid(it->valuestring)) {
            snprintf(err, errlen, "unknown boot_led");
            return false;
        }
        snprintf(next.boot_led, sizeof(next.boot_led), "%s", it->valuestring);
    }
    if ((it = cJSON_GetObjectItem(root, "lcd_profile"))) {
        if (!cJSON_IsString(it) || (strcmp(it->valuestring, "vivid") != 0 &&
                                    strcmp(it->valuestring, "soft") != 0)) {
            snprintf(err, errlen, "lcd_profile vivid|soft (applies after reboot)");
            return false;
        }
        snprintf(next.lcd_profile, sizeof(next.lcd_profile), "%s", it->valuestring);
    }
    {
        /* ILI9341 datasheet ranges: VRH 0x03..0x3F, VMH/VML 0..0x64, VMF 0..0x7F */
        static const struct { const char *key; int lo, hi; size_t off; } lcd[] = {
            { "lcd_vrh",   3, 63,  offsetof(app_config_t, lcd_vrh) },
            { "lcd_mhz",   20, 80, offsetof(app_config_t, lcd_mhz) },
            { "lcd_hz",    70, 119, offsetof(app_config_t, lcd_hz) },
            { "lcd_vcomh", 0, 100, offsetof(app_config_t, lcd_vcomh) },
            { "lcd_vcoml", 0, 100, offsetof(app_config_t, lcd_vcoml) },
            { "lcd_voff",  0, 127, offsetof(app_config_t, lcd_voff) },
            { "bl_day",    1, 100, offsetof(app_config_t, bl_day) },
            { "bl_night",  0, 100, offsetof(app_config_t, bl_night) },
            { "lcd_sat",   0, 200, offsetof(app_config_t, lcd_sat) },
            { "lcd_exposure",   -100, 100, offsetof(app_config_t, lcd_exposure) },
            { "lcd_contrast",   -100, 100, offsetof(app_config_t, lcd_contrast) },
            { "lcd_gamma",        50, 200, offsetof(app_config_t, lcd_gamma) },
            { "lcd_highlights", -100, 100, offsetof(app_config_t, lcd_highlights) },
            { "lcd_shadows",    -100, 100, offsetof(app_config_t, lcd_shadows) },
            { "lcd_warmth",     -100, 100, offsetof(app_config_t, lcd_warmth) },
            { "lcd_tint",       -100, 100, offsetof(app_config_t, lcd_tint) },
            { "lcd_vibrance",   -100, 100, offsetof(app_config_t, lcd_vibrance) },
            { "lcd_sharpen",       0, 100, offsetof(app_config_t, lcd_sharpen) },
        };
        for (size_t k = 0; k < sizeof(lcd) / sizeof(lcd[0]); k++) {
            if ((it = cJSON_GetObjectItem(root, lcd[k].key))) {
                if (!cJSON_IsNumber(it) || it->valueint < lcd[k].lo || it->valueint > lcd[k].hi) {
                    snprintf(err, errlen, "%s %d..%d", lcd[k].key, lcd[k].lo, lcd[k].hi);
                    return false;
                }
                *(int *)((char *)&next + lcd[k].off) = it->valueint;
            }
        }
    }

    /* location: {"city","home_lat","home_lon"} from the apps' city search */
    if ((it = cJSON_GetObjectItem(root, "home_lat"))) {
        if (!cJSON_IsNumber(it) || it->valuedouble < -90 || it->valuedouble > 90) {
            snprintf(err, errlen, "home_lat -90..90");
            return false;
        }
        next.home_lat = (float)it->valuedouble;
    }
    if ((it = cJSON_GetObjectItem(root, "home_lon"))) {
        if (!cJSON_IsNumber(it) || it->valuedouble < -180 || it->valuedouble > 180) {
            snprintf(err, errlen, "home_lon -180..180");
            return false;
        }
        next.home_lon = (float)it->valuedouble;
    }
    if ((it = cJSON_GetObjectItem(root, "city"))) {
        if (!cJSON_IsString(it) || strlen(it->valuestring) == 0 || strlen(it->valuestring) >= sizeof(next.city)) {
            snprintf(err, errlen, "city 1..31 chars");
            return false;
        }
        snprintf(next.city, sizeof(next.city), "%s", it->valuestring);
    }
    bool loc_changed = next.home_lat != g_cfg.home_lat || next.home_lon != g_cfg.home_lon;
    bool lcd_changed = next.lcd_vrh != g_cfg.lcd_vrh || next.lcd_vcomh != g_cfg.lcd_vcomh ||
                       next.lcd_vcoml != g_cfg.lcd_vcoml || next.lcd_voff != g_cfg.lcd_voff;
    bool hz_changed = next.lcd_hz != g_cfg.lcd_hz;
    bool pic_changed = next.lcd_sat != g_cfg.lcd_sat ||
                       next.lcd_exposure != g_cfg.lcd_exposure ||
                       next.lcd_contrast != g_cfg.lcd_contrast ||
                       next.lcd_gamma != g_cfg.lcd_gamma ||
                       next.lcd_highlights != g_cfg.lcd_highlights ||
                       next.lcd_shadows != g_cfg.lcd_shadows ||
                       next.lcd_warmth != g_cfg.lcd_warmth ||
                       next.lcd_tint != g_cfg.lcd_tint ||
                       next.lcd_vibrance != g_cfg.lcd_vibrance ||
                       next.lcd_sharpen != g_cfg.lcd_sharpen;
    g_cfg = next;
    if (hz_changed) {
        display_set_refresh(g_cfg.lcd_hz);
    }
    if (pic_changed) {
        display_set_picture();
    }
    if (loc_changed) {
        g_location_changed = true;
    }
    if (lcd_changed && strcmp(g_cfg.lcd_profile, "soft") != 0) {
        display_apply_tuning(g_cfg.lcd_vrh, g_cfg.lcd_vcomh, g_cfg.lcd_vcoml, g_cfg.lcd_voff);
    }
    wallpaper_select(g_cfg.wallpaper_index);
    config_save();
    ESP_LOGI(TAG, "config updated");
    return true;
}

/* ---- derived ------------------------------------------------------------- */

int config_dwell_for(int slide_id)
{
    if (slide_id < 1 || slide_id > 12) {
        return 5;
    }
    int v = g_cfg.slide_dwell_s[slide_id - 1];
    if (v < 3) {
        v = 3;
    }
    if (v > 120) {
        v = 120;
    }
    return v;
}

bool config_slide_enabled(int slide_id)
{
    if (slide_id < 1 || slide_id > 12) {
        return false;
    }
    return g_cfg.slide_enabled[slide_id - 1] != 0;
}

static int local_minutes(void)
{
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    return tm.tm_hour * 60 + tm.tm_min;
}

bool config_quiet_now(void)
{
    /* off by choice, or the clock is still on 1970 and would guess the hour */
    if (!g_cfg.quiet_enabled || !time_is_synced()) {
        return false;
    }
    int start = config_parse_hhmm(g_cfg.quiet_start);
    int end = config_parse_hhmm(g_cfg.quiet_end);
    if (start < 0 || end < 0 || start == end) {
        return false;
    }
    int now = local_minutes();
    if (start < end) {
        return now >= start && now < end;
    }
    return now >= start || now < end;
}

int config_quiet_minutes_left(void)
{
    int end = config_parse_hhmm(g_cfg.quiet_end);
    int now = local_minutes();
    if (end < 0 || !config_quiet_now()) {
        return 0;
    }
    int left = end - now;
    if (left <= 0) {
        left += 1440;
    }
    return left;
}
