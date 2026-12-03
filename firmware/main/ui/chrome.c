#include "ui_internal.h"

#include <stdio.h>
#include <string.h>
#include "esp_timer.h"

void chrome_create(lv_obj_t *parent, chrome_t *c, int y)
{
    memset(c, 0, sizeof(*c));
    if (y == CHROME_NONE) {
        return;
    }

    c->fresh = lv_label_create(parent);
    lv_label_set_text(c->fresh, "");
    lv_obj_set_pos(c->fresh, 8, y);
    theme_style_label(c->fresh, &tiny_12, C_MUTED);

    static const int xs[3] = { 214, 219, 224 };
    static const int ys[3] = { 13, 11, 9 };
    static const int hs[3] = { 4, 6, 8 };
    for (int i = 0; i < 3; i++) {
        c->bars[i] = lv_obj_create(parent);
        lv_obj_remove_style_all(c->bars[i]);
        lv_obj_set_pos(c->bars[i], xs[i], ys[i] - 2 + y);
        lv_obj_set_size(c->bars[i], 3, hs[i]);
        lv_obj_set_style_bg_color(c->bars[i], theme_color(C_LINE), 0);
        lv_obj_set_style_bg_opa(c->bars[i], LV_OPA_COVER, 0);
        lv_obj_set_style_radius(c->bars[i], 1, 0);
    }

    c->bang = lv_label_create(parent);
    lv_label_set_text(c->bang, "!");
    lv_obj_set_pos(c->bang, 229, y);
    theme_style_label(c->bang, &tiny_12, C_AMBER);
    lv_obj_add_flag(c->bang, LV_OBJ_FLAG_HIDDEN);
}

void chrome_update(chrome_t *c, const char *prefix, int64_t updated_us,
                   int rssi, bool online)
{
    if (!c->fresh) {
        return;
    }
    char buf[32];
    if (updated_us > 0) {
        int64_t age = (esp_timer_get_time() - updated_us) / 1000000;
        if (age < 0) {
            age = 0;
        }
        if (age < 60) {
            snprintf(buf, sizeof(buf), "%s %llds", prefix, (long long)age);
        } else if (age < 3600) {
            snprintf(buf, sizeof(buf), "%s %lldm", prefix, (long long)(age / 60));
        } else {
            snprintf(buf, sizeof(buf), "%s %lldh", prefix, (long long)(age / 3600));
        }
    } else {
        snprintf(buf, sizeof(buf), "%s --", prefix);
    }
    lv_label_set_text(c->fresh, buf);

    int lit = 0;
    uint32_t lit_color = C_TEXT;
    if (online) {
        if (rssi >= -55) {
            lit = 3;
        } else if (rssi >= -70) {
            lit = 2;
        } else if (rssi >= -80) {
            lit = 1;
            lit_color = C_AMBER;
        }
    }
    for (int i = 0; i < 3; i++) {
        uint32_t col = i < lit ? lit_color : C_LINE;
        lv_obj_set_style_bg_color(c->bars[i], theme_color(col), 0);
    }
    if (online) {
        lv_obj_add_flag(c->bang, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_clear_flag(c->bang, LV_OBJ_FLAG_HIDDEN);
    }
}

const char *weather_glyph(int code, int is_day)
{
    if (code == 0 || code == 1) {
        return is_day ? "\xE2\x98\x80" : "\xE2\x98\xBD";   /* ☀ / ☽ */
    }
    if (code == 2 || code == 3 || code == 45 || code == 48) {
        return "\xE2\x98\x81";                              /* ☁ */
    }
    if (code >= 51 && code <= 67) {
        return "\xE2\x98\x82";                              /* ☂ */
    }
    if (code >= 71 && code <= 77) {
        return "\xE2\x9D\x84";                              /* ❄ */
    }
    if (code >= 80 && code <= 82) {
        return "\xE2\x98\x94";                              /* ☔ */
    }
    if (code >= 85 && code <= 86) {
        return "\xE2\x9D\x84";                              /* ❄ */
    }
    if (code >= 95) {
        return "\xE2\x9A\xA1";                              /* ⚡ */
    }
    return "\xE2\x98\x81";
}

uint32_t aqi_color(int aqi)
{
    if (aqi <= 50)  return C_GOOD;
    if (aqi <= 100) return 0xF2C94C;
    if (aqi <= 150) return 0xF2994A;
    if (aqi <= 200) return C_BAD;
    if (aqi <= 300) return 0xA45AE0;
    return 0x8B1A1A;
}

uint32_t condition_top(int code, int is_day)
{
    if (code <= 1) return is_day ? 0x071A33 : 0x05060F;
    if (code <= 3) return 0x101820;
    if (code <= 48) return 0x1A1A1C;
    if (code <= 57) return 0x0A1C24;
    if (code <= 67) return 0x06141E;
    if (code <= 77) return 0x101820;
    if (code <= 82) return 0x06141E;
    if (code <= 86) return 0x101820;
    return 0x0C0716;
}

uint32_t condition_bottom(int code, int is_day)
{
    if (code <= 1) return is_day ? 0x2A6DA8 : 0x0C1030;
    if (code <= 3) return 0x2A3644;
    if (code <= 48) return 0x3A3A3E;
    if (code <= 57) return 0x1E3F4E;
    if (code <= 67) return 0x14364A;
    if (code <= 77) return 0x2E3A46;
    if (code <= 82) return 0x14364A;
    if (code <= 86) return 0x2E3A46;
    return 0x241040;
}
