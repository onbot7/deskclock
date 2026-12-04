#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "cJSON.h"

#define CFG_STR_LEN   64
#define CFG_TOKEN_LEN 33

#define BOOT_BG_BLACK     (-1)
#define BOOT_BG_ACCENT    (-2)
#define BOOT_BG_WALLPAPER (-3)

typedef struct {
    char wifi_ssid[33];
    char wifi_pass[65];
    char api_token[CFG_TOKEN_LEN];
    char hostname[33];
    char lastfm_user[CFG_STR_LEN];
    char lastfm_key[CFG_STR_LEN];
    float home_lat;
    /* display name of the home location (weather label); set with lat/lon */
    char  city[32];
    float home_lon;
    int utc_offset_s;       /* local time zone, from the weather service for the city */

    int wx_poll_s;
    int aqi_poll_s;
    int usgs_poll_s;
    int app_presence_timeout_s;
    int offline_reboot_threshold_s;

    int slide_order[12];
    int slide_enabled[12];
    int slide_dwell_s[12];

    char led_mode[16];
    char led_palette[16];
    int  led_speed;
    int  led_intensity;
    int  led_color;         /* 0xRRGGBB for the "custom" palette (colour picker) */
    int  led_max_ma;

    char quiet_start[6];
    char quiet_end[6];
    bool quiet_enabled;     /* false: quiet hours never apply */

    int   near_radius_km;
    float near_min_mag;
    float global_min_mag;

    int   quake_interrupt_min_mag_x10;
    int   quake_interrupt_radius_km;
    int   quake_interrupt_age_min;
    int   quake_interrupt_hold_s;

    bool cover_blur;

    /* Slot in the wall partition shown on the clock slide (0..2). */
    int wallpaper_index;

    /* Metro accent colour, 0xRRGGBB. Default Zune magenta. */
    int accent_rgb;
    /* true: accent follows the wallpaper (wall_tone); set false by a manual accent */
    bool accent_auto;

    /* LED ring animation while booting (led_boot_mode_valid). */
    char boot_led[12];

    /* ILI9341 analogue profile, applied at boot: "vivid" | "soft". */
    char lcd_profile[8];
    /* Live panel drive tuning (display_apply_tuning). Defaults = Adafruit. */
    int lcd_vrh, lcd_vcomh, lcd_vcoml, lcd_voff;
    int lcd_mhz;            /* SPI clock, 20..80; applied at boot */
    int lcd_hz;             /* panel scan rate, 70..119 Hz; live */
    /* boot screen (POST /config, preview with /cmd {"preview_boot":true}) */
    char boot_text[16];     /* big line, default "onbot" */
    char boot_sub[24];      /* small line under it, may be empty */
    char boot_icon[8];      /* "clock" (animated logo), "none", "logo" (uploaded), or one icon_48 glyph */
    int boot_bg;            /* BOOT_BG_* or 0xRRGGBB */
    int boot_fg;            /* 0xRRGGBB for text and logo */
    int wall_rotate_min;    /* 0 = off, else switch to the next saved wallpaper every N minutes */
    bool music_hold;        /* keep the music slide up while something plays (lyrics view) */
    bool paired;
    bool pair_offered;     /* the automatic Pair Mode after setup was shown once */            /* an app has used the token: stop offering the pairing code */
    /* Backlight % (needs LED pin on CONFIG_DESKCLOCK_BL_GPIO); night = quiet hours. */
    int bl_day, bl_night;
    /* Software colour saturation %, 0..200 (100 = untouched); live */
    int lcd_sat;
    /* Software picture pipeline (display.c / picture.c), all live; defaults
     * are "no change": exposure, contrast, highlights, shadows, warmth, tint,
     * vibrance -100..100 (0); gamma 50..200 (100 = 1.00); sharpen 0..100 (0) */
    int lcd_exposure, lcd_contrast, lcd_gamma, lcd_highlights, lcd_shadows;
    int lcd_warmth, lcd_tint, lcd_vibrance, lcd_sharpen;
} app_config_t;

extern app_config_t g_cfg;

void config_init(void);
void config_save(void);
/* New random API token (saved). Every paired phone has to pair again. */
void config_new_token(void);
/* The first-boot LED settings (mode, palette, speed, intensity, colour,
 * current cap) into c; the caller saves. */
void config_led_defaults(app_config_t *c);

void config_to_json(cJSON *root);
/* Returns true on success. On failure err is filled and g_cfg is untouched. */
bool config_apply_json(const cJSON *root, char *err, size_t errlen);

int  config_dwell_for(int slide_id);
bool config_slide_enabled(int slide_id);
bool config_quiet_now(void);
int  config_quiet_minutes_left(void);

/* "23:00" -> 1380; -1 on parse error */
int  config_parse_hhmm(const char *s);

/* set by config_apply_json when the location changes; net task refetches */
extern volatile bool g_location_changed;
