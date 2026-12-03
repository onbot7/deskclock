#pragma once

#include "lvgl.h"
#include "app_state.h"
#include "theme.h"
#include "textimg.h"

LV_FONT_DECLARE(clock_96);
LV_FONT_DECLARE(num_48);
LV_FONT_DECLARE(title_24);
LV_FONT_DECLARE(hub_44);
LV_FONT_DECLARE(date_26);
LV_FONT_DECLARE(body_18);
LV_FONT_DECLARE(small_14);
LV_FONT_DECLARE(tiny_12);
LV_FONT_DECLARE(icon_48);
LV_FONT_DECLARE(icon_24);

#define SCREEN_W 240
#define SCREEN_H 320

typedef struct {
    lv_obj_t *fresh;
    lv_obj_t *bars[3];
    lv_obj_t *bang;
} chrome_t;

/* y: 2 = top strip (clock, music), CHROME_BOTTOM on hub slides */
#define CHROME_BOTTOM 304
#define CHROME_NONE  (-1)   /* no status strip (hub slides): chrome_update is a no-op */
void chrome_create(lv_obj_t *parent, chrome_t *c, int y);
void chrome_update(chrome_t *c, const char *prefix, int64_t updated_us,
                   int rssi, bool online);

const char *weather_glyph(int code, int is_day);
uint32_t aqi_color(int aqi);
uint32_t condition_top(int code, int is_day);
uint32_t condition_bottom(int code, int is_day);

/* slide builders */
typedef struct clock_slide clock_slide_t;
clock_slide_t *clock_create(lv_obj_t *parent);
void clock_update(clock_slide_t *s, const app_state_t *st);
void clock_enter(clock_slide_t *s);     /* entrance glide when shown */

typedef struct weather_slide weather_slide_t;
weather_slide_t *weather_create(lv_obj_t *parent);
void weather_update(weather_slide_t *s, const app_state_t *st);

typedef struct media_slide media_slide_t;
media_slide_t *media_create(lv_obj_t *parent);
void media_update(media_slide_t *s, const app_state_t *st);

typedef struct quake_slide quake_slide_t;
quake_slide_t *quake_create(lv_obj_t *parent);
void quake_update(quake_slide_t *s, const app_state_t *st);

typedef struct notify_slide notify_slide_t;
notify_slide_t *notify_create(lv_obj_t *parent);
void notify_update(notify_slide_t *s, const app_state_t *st);

typedef struct focus_slide focus_slide_t;
focus_slide_t *focus_create(lv_obj_t *parent);
void focus_update(focus_slide_t *s, const app_state_t *st);
#include "pomodoro.h"
uint32_t focus_phase_color(const pomo_t *p);

typedef struct card_slide card_slide_t;
card_slide_t *card1_create(lv_obj_t *parent);
card_slide_t *card2_create(lv_obj_t *parent);
card_slide_t *card3_create(lv_obj_t *parent);
card_slide_t *card4_create(lv_obj_t *parent);
void card_update(card_slide_t *s, const app_state_t *st);
bool card_has_data(int index, int weekday_mon0, int hour);
int  card_dwell(int index);
void card_title(int index, char *buf, size_t len);
const char *card_led(int index, char *buf, size_t len);

/* Dimmed-wallpaper background shared by the slides (backdrop.c). */
bool backdrop_available(void);
lv_obj_t *backdrop_attach(lv_obj_t *slide);
void backdrop_refresh(lv_obj_t *img);

/* Phone-drawn text lines for the music slide (media_text.c). */
uint32_t media_text_sync(void);         /* adopt new lines; bitmask of changed slots */
const void *media_text_src(int slot);   /* TEXT_* image source or NULL */
int media_text_h(int slot);
/* Boot logo (RLE4/A4 mask from /boot/logo): takes the buffer, returns an
 * image source drawn with the image recolor, or NULL. Free after boot. */
/* Home as the screen shows it: a demo city (New York) during the showcase,
 * so a demo never reveals where the clock lives. */
const char *ui_city(void);
double ui_home_lat(void);
double ui_home_lon(void);
/* Quake distance (km) and bearing (degrees from north) from that home;
 * random but stable per event during the showcase */
int ui_quake_km(const quake_info_t *q);
double ui_quake_bearing(const quake_info_t *q);
/* "just now", "26 min ago", "3 h ago" (screen_quake.c) */
void quake_age_text(char *buf, size_t len, int64_t age_s);
const void *media_text_logo_set(uint8_t *body, size_t len);
void media_text_logo_free(void);

/* Music slide is held on screen (pad hold, app pin, or keep-music-on). */
bool ui_lyrics_view(void);

/* Ring effect owned by the slide on screen: cleared when the slide changes. */
void ui_slide_led(const char *mode);


typedef struct system_slide system_slide_t;
system_slide_t *system_create(lv_obj_t *parent);
void system_update(system_slide_t *s, const app_state_t *st);
void system_sample(void);           /* 1 Hz, keeps the RSSI sparkline */

/* boot animation */
void boot_create(lv_obj_t *parent);
bool boot_active(void);
int  boot_elapsed_ms(void);
void boot_finish(void);
void boot_set_status(const char *text);   /* "connecting to Wi-Fi" ... */

/* overlays */
typedef struct overlay_screen overlay_t;
overlay_t *overlay_create(lv_obj_t *parent);
void overlay_show_alert(overlay_t *o, const app_state_t *st);
void overlay_show_provision(overlay_t *o, const app_state_t *st);
void overlay_show_standby(overlay_t *o, const app_state_t *st);
void overlay_hide(overlay_t *o);
void overlay_show_pair(overlay_t *o, const app_state_t *st);   /* Pair Mode */
bool overlay_pair_shown(overlay_t *o);
