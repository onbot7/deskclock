#include "weather.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "esp_log.h"
#include "cJSON.h"
#include "app_state.h"
#include "config.h"
#include "time_sync.h"
#include "util/http_get.h"

static const char *TAG = "weather";

#define WX_BUF 8192

static const cJSON *get(const cJSON *o, const char *k)
{
    return cJSON_GetObjectItemCaseSensitive(o, k);
}

static float numf(const cJSON *o, const char *k, float def)
{
    const cJSON *v = get(o, k);
    return cJSON_IsNumber(v) ? (float)v->valuedouble : def;
}

static int numi(const cJSON *o, const char *k, int def)
{
    const cJSON *v = get(o, k);
    return cJSON_IsNumber(v) ? v->valueint : def;
}

const char *weather_condition_text(int code)
{
    switch (code) {
    case 0:  return "Clear sky";
    case 1:  return "Mainly clear";
    case 2:  return "Partly cloudy";
    case 3:  return "Overcast";
    case 45: return "Fog";
    case 48: return "Rime fog";
    case 51: return "Light drizzle";
    case 53: return "Drizzle";
    case 55: return "Heavy drizzle";
    case 56: case 57: return "Freezing drizzle";
    case 61: return "Light rain";
    case 63: return "Rain";
    case 65: return "Heavy rain";
    case 66: case 67: return "Freezing rain";
    case 71: return "Light snow";
    case 73: return "Snow";
    case 75: return "Heavy snow";
    case 77: return "Snow grains";
    case 80: return "Light showers";
    case 81: return "Showers";
    case 82: return "Violent showers";
    case 85: case 86: return "Snow showers";
    case 95: return "Thunderstorm";
    case 96: case 99: return "Thunderstorm with hail";
    default: return "Unknown";
    }
}

bool weather_code_is_precip(int code)
{
    return (code >= 51 && code <= 67) || (code >= 71 && code <= 77) ||
           (code >= 80 && code <= 86) || (code >= 95 && code <= 99);
}

static const char *aqi_band(int aqi)
{
    if (aqi <= 50)  return "Good";
    if (aqi <= 100) return "Moderate";
    if (aqi <= 150) return "Unhealthy (sensitive)";
    if (aqi <= 200) return "Unhealthy";
    if (aqi <= 300) return "Very unhealthy";
    return "Hazardous";
}

static void iso_time_part(const char *iso, char *out, size_t len)
{
    out[0] = '\0';
    if (!iso) {
        return;
    }
    const char *t = strchr(iso, 'T');
    if (!t || strlen(t + 1) < 5) {
        return;
    }
    snprintf(out, len, "%.5s", t + 1);
}

static void parse_hour(const char *iso, int *hour)
{
    *hour = 0;
    if (!iso) {
        return;
    }
    const char *t = strchr(iso, 'T');
    if (t) {
        *hour = atoi(t + 1);
    }
}

static bool poll_forecast(char *buf);

/* The 8 KB reply buffer lives only for the poll (every 10 min): kept for
 * good it was 8 KB less for everything else on a heap that ran out. */
bool weather_poll_forecast(void)
{
    char *buf = malloc(WX_BUF);
    if (!buf) {
        ESP_LOGE(TAG, "no memory for weather buffer");
        return false;
    }
    bool ok = poll_forecast(buf);
    free(buf);
    return ok;
}

static bool poll_forecast(char *buf)
{

    char url[512];
    snprintf(url, sizeof(url),
             "https://api.open-meteo.com/v1/forecast?latitude=%.5f&longitude=%.5f"
             "&current=temperature_2m,relative_humidity_2m,apparent_temperature,"
             "is_day,precipitation,weather_code,pressure_msl,wind_speed_10m"
             "&hourly=temperature_2m,weather_code,precipitation_probability"
             "&daily=weather_code,temperature_2m_max,temperature_2m_min,"
             "uv_index_max,sunrise,sunset"
             "&timezone=auto&forecast_days=2",
             g_cfg.home_lat, g_cfg.home_lon);

    int n = http_get(url, buf, WX_BUF);
    if (n <= 0) {
        return false;
    }

    cJSON *root = cJSON_Parse(buf);
    if (!root) {
        ESP_LOGW(TAG, "forecast JSON parse failed");
        return false;
    }
    /* the configured city's UTC offset (DST included) becomes the clock's */
    const cJSON *off = cJSON_GetObjectItem(root, "utc_offset_seconds");
    if (cJSON_IsNumber(off) && off->valueint != g_cfg.utc_offset_s &&
        off->valueint >= -14 * 3600 && off->valueint <= 14 * 3600) {
        g_cfg.utc_offset_s = off->valueint;
        time_set_utc_offset(g_cfg.utc_offset_s);
        config_save();
        ESP_LOGI(TAG, "time zone now UTC%+d s", g_cfg.utc_offset_s);
    }

    /* Start from the existing values so an AQI-only update does not wipe fields. */
    weather_info_t w;
    {
        app_state_t *st = app_state_lock();
        w = st->weather;
        app_state_unlock();
    }

    const cJSON *cur = get(root, "current");
    if (cJSON_IsObject(cur)) {
        w.temp_c = numf(cur, "temperature_2m", w.temp_c);
        w.feels_c = numf(cur, "apparent_temperature", w.feels_c);
        w.humidity = numi(cur, "relative_humidity_2m", w.humidity);
        w.wind_kmh = numf(cur, "wind_speed_10m", w.wind_kmh);
        w.pressure_hpa = numf(cur, "pressure_msl", w.pressure_hpa);
        w.code = numi(cur, "weather_code", w.code);
        w.is_day = numi(cur, "is_day", w.is_day);
        w.precip_mm = numf(cur, "precipitation", w.precip_mm);
    }

    const cJSON *daily = get(root, "daily");
    if (cJSON_IsObject(daily)) {
        const cJSON *tmax = get(daily, "temperature_2m_max");
        const cJSON *tmin = get(daily, "temperature_2m_min");
        const cJSON *uv = get(daily, "uv_index_max");
        const cJSON *sunrise = get(daily, "sunrise");
        const cJSON *sunset = get(daily, "sunset");
        if (cJSON_IsArray(tmax)) {
            const cJSON *v = cJSON_GetArrayItem(tmax, 0);
            if (cJSON_IsNumber(v)) w.tmax_c = (float)v->valuedouble;
        }
        if (cJSON_IsArray(tmin)) {
            const cJSON *v = cJSON_GetArrayItem(tmin, 0);
            if (cJSON_IsNumber(v)) w.tmin_c = (float)v->valuedouble;
        }
        if (cJSON_IsArray(uv)) {
            const cJSON *v = cJSON_GetArrayItem(uv, 0);
            if (cJSON_IsNumber(v)) w.uv = (float)v->valuedouble;
        }
        if (cJSON_IsArray(sunrise)) {
            const cJSON *v = cJSON_GetArrayItem(sunrise, 0);
            if (cJSON_IsString(v)) iso_time_part(v->valuestring, w.sunrise, sizeof(w.sunrise));
        }
        if (cJSON_IsArray(sunset)) {
            const cJSON *v = cJSON_GetArrayItem(sunset, 0);
            if (cJSON_IsString(v)) iso_time_part(v->valuestring, w.sunset, sizeof(w.sunset));
        }
    }

    const cJSON *hourly = get(root, "hourly");
    if (cJSON_IsObject(hourly)) {
        const cJSON *times = get(hourly, "time");
        const cJSON *temps = get(hourly, "temperature_2m");
        const cJSON *codes = get(hourly, "weather_code");
        const cJSON *prec = get(hourly, "precipitation_probability");
        int hcount = cJSON_GetArraySize(times);
        struct tm tm;
        time_get_local(&tm);
        int base = tm.tm_hour;
        for (int k = 0; k < 4; k++) {
            int idx = base + k * 3;
            if (idx >= hcount) {
                break;
            }
            const cJSON *tv = cJSON_GetArrayItem(times, idx);
            const cJSON *tempv = cJSON_GetArrayItem(temps, idx);
            const cJSON *codev = cJSON_GetArrayItem(codes, idx);
            const cJSON *pv = cJSON_GetArrayItem(prec, idx);
            int hour = 0;
            parse_hour(cJSON_IsString(tv) ? tv->valuestring : NULL, &hour);
            w.hourly[k].hour = hour;
            w.hourly[k].temp_c = cJSON_IsNumber(tempv) ? (float)tempv->valuedouble : w.temp_c;
            w.hourly[k].code = cJSON_IsNumber(codev) ? codev->valueint : w.code;
            w.hourly[k].precip_pct = cJSON_IsNumber(pv) ? pv->valueint : 0;
        }
    }

    w.valid = true;
    app_state_set_weather(&w);
    cJSON_Delete(root);
    ESP_LOGI(TAG, "forecast %.1fC code=%d aqi=%d", w.temp_c, w.code, w.aqi);
    return true;
}

bool weather_poll_aqi(void)
{
    char buf[4096];
    char url[384];
    snprintf(url, sizeof(url),
             "https://air-quality-api.open-meteo.com/v1/air-quality"
             "?latitude=%.5f&longitude=%.5f&current=us_aqi,pm2_5,pm10"
             "&timezone=auto",
             g_cfg.home_lat, g_cfg.home_lon);

    int n = http_get(url, buf, sizeof(buf));
    if (n <= 0) {
        return false;
    }
    cJSON *root = cJSON_Parse(buf);
    if (!root) {
        return false;
    }
    const cJSON *cur = get(root, "current");
    if (!cJSON_IsObject(cur)) {
        cJSON_Delete(root);
        return false;
    }

    weather_info_t w;
    {
        app_state_t *st = app_state_lock();
        w = st->weather;
        app_state_unlock();
    }
    w.aqi = numi(cur, "us_aqi", -1);
    w.has_aqi = w.aqi >= 0;
    w.pm2_5 = numf(cur, "pm2_5", w.pm2_5);
    w.pm10 = numf(cur, "pm10", w.pm10);
    snprintf(w.aqi_band, sizeof(w.aqi_band), "%s", w.has_aqi ? aqi_band(w.aqi) : "");
    app_state_set_weather(&w);
    cJSON_Delete(root);
    ESP_LOGI(TAG, "aqi=%d (%s)", w.aqi, w.aqi_band);
    return true;
}
