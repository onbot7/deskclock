#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#define SLIDE_COUNT        12
#define NOTIFY_SLOTS       5
#define MEDIA_TEXT_LEN     128
#define MEDIA_META_LEN     96
#define PLACE_LEN          96
#define ART_ID_LEN         48

typedef enum {
    NET_OFFLINE = 0,
    NET_CONNECTING,
    NET_ONLINE,
} net_state_t;

typedef enum {
    APP_BOOT = 0,
    APP_PROVISION,
    APP_ONLINE,
    APP_INTERRUPT,
    APP_STANDBY,
} app_mode_t;

typedef struct {
    char     source[16];
    bool     playing;
    char     title[MEDIA_TEXT_LEN];
    char     artist[MEDIA_META_LEN];
    char     album[MEDIA_META_LEN];
    uint32_t duration_ms;
    uint32_t position_ms;
    float    rate;
    bool     loved;
    bool     has_plays;
    int      plays;
    char     art_id[ART_ID_LEN];
    int64_t  pos_ts_us;          /* esp_timer timestamp when position was set */
} media_info_t;

typedef struct {
    int   hour;
    float temp_c;
    int   code;
    int   precip_pct;
} hourly_slot_t;

typedef struct {
    bool    valid;
    float   temp_c;
    float   feels_c;
    int     humidity;
    float   wind_kmh;
    float   pressure_hpa;
    int     code;
    int     is_day;
    float   uv;
    int     aqi;
    bool    has_aqi;
    char    aqi_band[24];
    float   pm2_5;
    float   pm10;
    float   precip_mm;
    char    sunrise[8];
    char    sunset[8];
    float   tmax_c;
    float   tmin_c;
    hourly_slot_t hourly[4];
    int64_t updated_us;
} weather_info_t;

typedef struct {
    bool    valid;
    char    id[24];
    float   mag;
    char    place[PLACE_LEN];
    int     distance_km;
    float   depth_km;
    int     est_mmi;
    int     mmi;                 /* 0 = not published */
    int64_t age_s;
    int64_t time_epoch;
    float   lat;
    float   lon;
    bool    interrupt;
    char    src[8];              /* usgs / emsc / gfz */
    int64_t updated_us;
} quake_info_t;

typedef struct {
    bool    active;
    int64_t until_us;
} alert_info_t;

typedef struct {
    char app[40];
    char title[96];
    char text[192];
    int64_t ts;
} notify_info_t;

typedef struct {
    net_state_t  net;
    app_mode_t   mode;
    char         state[16];      /* ONLINE / OFFLINE / OTA / INTERRUPT ... */

    media_info_t media;
    weather_info_t weather;
    quake_info_t quake;

    int  slide;                  /* currently visible slide id, 0 = none */
    int  slide_pin;              /* 0 = rotate, else pinned slide id */
    int64_t pin_until_us;        /* temporary pin from the touch pad */
    char slide_name[24];

    int64_t last_notify_ts;
    int64_t last_art_ts;
    char    art_id[ART_ID_LEN];

    alert_info_t alert;

    notify_info_t notify[NOTIFY_SLOTS];
    int notify_count;            /* valid entries, <= NOTIFY_SLOTS */
    uint32_t notify_total;       /* ever received; newest = (total-1) % SLOTS */

    int64_t boot_us;
} app_state_t;

void         app_state_init(void);
app_state_t *app_state_lock(void);       /* returns pointer, caller must unlock */
void         app_state_unlock(void);
void         app_state_copy(app_state_t *out);

/* helpers that take the lock internally */
void app_state_set_net(net_state_t net);
void app_state_set_mode(app_mode_t mode);
void app_state_set_media(const media_info_t *m);
void app_state_set_weather(const weather_info_t *w);
void app_state_set_quake(const quake_info_t *q);
void app_state_set_slide(int slide, const char *name);
void app_state_pin_slide(int slide, int seconds);   /* 0 slide = resume rotation */
void app_state_set_art_id(const char *art_id);
/* i = 0 newest .. notify_count-1 oldest; NULL if out of range */
const notify_info_t *app_state_notify_at(const app_state_t *st, int i);
void app_state_note_notify(const char *app, const char *title, const char *text, int64_t ts);
void app_state_raise_alert(int hold_s);
void app_state_dismiss_alert(void);

const char *slide_name_for(int id);
