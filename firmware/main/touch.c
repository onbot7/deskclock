#include "touch.h"

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "app_state.h"
#include "ui/ui.h"
#if !CONFIG_DESKCLOCK_QEMU
#include "driver/touch_sens.h"
#endif

/* Foil pad behind the front acrylic on GPIO32 = TOUCH_PAD_NUM9.
 *
 * The ESP32 touch peripheral reports a charge/discharge count that DROPS when
 * a finger adds capacitance. Through 3 mm acrylic the drop is small (a few %),
 * so: the driver's software IIR filter (20 ms), a slow baseline that only tracks while
 * untouched (follows humidity/temperature drift), and a relative threshold
 * with debounce. Tap = dismiss alert or next slide; hold >= 800 ms then
 * release = pin; hold 3 s = show the pairing code (fires while held). */

static const char *TAG = "touch";

#define PAD          9          /* TOUCH_PAD_NUM9 = GPIO32 */
#define PERIOD_MS    20
#define DROP_PCT     3          /* touched when raw < base * (100 - 3) % */
#define DEBOUNCE     2          /* consecutive samples = 40 ms */
#define HOLD_MS      800
#define LONG_HOLD_MS 3000

static volatile uint16_t s_raw, s_base;
static volatile uint32_t s_taps;
static bool s_ok;
#if !CONFIG_DESKCLOCK_QEMU
static touch_channel_handle_t s_chan;

/* Smoothed reading (driver's software IIR, 20 ms), same counts as the old driver */
static esp_err_t read_pad(uint16_t *out)
{
    uint32_t v = 0;
    esp_err_t e = touch_channel_read_data(s_chan, TOUCH_CHAN_DATA_TYPE_SMOOTH, &v);
    *out = v > 0xFFFF ? 0xFFFF : (uint16_t)v;
    return e;
}
#endif

uint16_t touch_raw(void) { return s_raw; }
uint16_t touch_baseline(void) { return s_base; }
uint32_t touch_taps(void) { return s_taps; }

void touch_init(void)
{
#if CONFIG_DESKCLOCK_QEMU
    ESP_LOGI(TAG, "QEMU: no touch sensor");
#else
    /* Same measurement as the legacy driver used: 0x7FFF cycles of the 8 MHz
     * clock (4.096 ms), widest swing 0.5..1.7 V (2.7 V high, 1 V attenuation)
     * for the best sensitivity through the acrylic, fastest charge slope,
     * floating initial voltage. So the counts and the 3 % threshold carry over. */
    touch_sensor_sample_config_t sample =
        TOUCH_SENSOR_V1_DEFAULT_SAMPLE_CONFIG(4.096f, TOUCH_VOLT_LIM_L_0V5, TOUCH_VOLT_LIM_H_1V7);
    touch_sensor_config_t sens_cfg = TOUCH_SENSOR_DEFAULT_BASIC_CONFIG(1, &sample);
    /* The default 320 us scan interval keeps the pad measuring almost all the
     * time, and the driver's filter timer busy-waits for the measurement to
     * finish (touch_ll_is_measure_done loop, priority 22 on core 0): ~20 % of
     * core 0 and a sluggish UI. 0x1000 RTC slow ticks at 150 kHz is the legacy
     * driver's pace; the filter only needs to run once per 20 ms poll. */
    sens_cfg.meas_interval_us = 27306.0f;
    touch_sensor_handle_t sens = NULL;
    if (touch_sensor_new_controller(&sens_cfg, &sens) != ESP_OK) {
        ESP_LOGE(TAG, "touch controller init failed");
        return;
    }
    touch_channel_config_t chan_cfg = {
        .abs_active_thresh = {0},           /* we threshold in software (baseline-relative) */
        .charge_speed = TOUCH_CHARGE_SPEED_7,
        .init_charge_volt = TOUCH_INIT_CHARGE_VOLT_FLOAT,
        .group = TOUCH_CHAN_TRIG_GROUP_BOTH,
    };
    touch_sensor_filter_config_t filt = TOUCH_SENSOR_DEFAULT_FILTER_CONFIG();
    filt.interval_ms = 20;                  /* = PERIOD_MS */
    if (touch_sensor_new_channel(sens, PAD, &chan_cfg, &s_chan) != ESP_OK ||
        touch_sensor_config_filter(sens, &filt) != ESP_OK ||
        touch_sensor_enable(sens) != ESP_OK ||
        touch_sensor_start_continuous_scanning(sens) != ESP_OK) {
        ESP_LOGE(TAG, "touch channel init failed");
        return;
    }
    s_ok = true;
    ESP_LOGI(TAG, "foil pad on GPIO32 (touch ch %d), drop threshold %d%%", PAD, DROP_PCT);
#endif
}

#if !CONFIG_DESKCLOCK_QEMU
static void touch_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(300));            /* let the filter settle */
    uint16_t v = 0;
    read_pad(&v);
    uint32_t base_x16 = (uint32_t)v << 4;       /* baseline in 1/16 units */
    int below = 0;
    bool down = false, held = false, long_held = false;
    int64_t down_at = 0;

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(PERIOD_MS));
        if (read_pad(&v) != ESP_OK) continue;
        uint32_t base = base_x16 >> 4;
        s_raw = v;
        s_base = (uint16_t)base;
        bool touched = base > 0 && (uint32_t)v * 100 < base * (100 - DROP_PCT);

        if (touched) {
            if (++below >= DEBOUNCE && !down) {
                down = true;
                held = false;
                long_held = false;
                down_at = esp_timer_get_time();
            }
        } else {
            below = 0;
            /* baseline tracks only while untouched: ~1/64 per 20 ms */
            base_x16 = base_x16 - (base_x16 >> 6) + (((uint32_t)v << 4) >> 6);
        }

        if (down && !held && esp_timer_get_time() - down_at >= HOLD_MS * 1000LL) {
            held = true;                        /* acted on at release, unless it becomes long */
        }
        if (down && held && !long_held && esp_timer_get_time() - down_at >= LONG_HOLD_MS * 1000LL) {
            long_held = true;
            ui_touch_long_hold();
            ESP_LOGI(TAG, "long hold: pairing code");
        }
        if (down && !touched) {
            down = false;
            if (held && !long_held) {
                ui_touch_hold();
                ESP_LOGI(TAG, "hold (raw %u base %u)", v, (unsigned)base);
            }
            if (!held) {
                s_taps++;
                app_state_t *st = app_state_lock();
                bool alert = st->alert.active;
                app_state_unlock();
                if (alert) {
                    app_state_dismiss_alert();
                } else {
                    ui_touch_tap();
                }
                ESP_LOGI(TAG, "tap (raw %u base %u)", v, (unsigned)base);
            }
        }
    }
}
#endif

void touch_start_task(void)
{
#if !CONFIG_DESKCLOCK_QEMU
    if (s_ok) {
        xTaskCreatePinnedToCore(touch_task, "touch", 2560, NULL, 4, NULL, 1);
    }
#endif
}
