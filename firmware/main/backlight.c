#include "backlight.h"

#include "driver/ledc.h"
#include "esp_log.h"
#include "sdkconfig.h"

static const char *TAG = "backlight";

#define BL_TIMER   LEDC_TIMER_1          /* timer 0 is free for anything else */
#define BL_CHANNEL LEDC_CHANNEL_1
#define BL_FREQ_HZ 20000                 /* above hearing, fine for an S8050 */
#define BL_RES     LEDC_TIMER_10_BIT
#define BL_MAX     ((1 << 10) - 1)

static bool s_ok;
static int s_percent = -1;

void backlight_init(void)
{
#if CONFIG_DESKCLOCK_BL_GPIO >= 0 && !CONFIG_DESKCLOCK_QEMU
    ledc_timer_config_t t = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = BL_RES,
        .timer_num = BL_TIMER,
        .freq_hz = BL_FREQ_HZ,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ledc_channel_config_t c = {
        .gpio_num = CONFIG_DESKCLOCK_BL_GPIO,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = BL_CHANNEL,
        .timer_sel = BL_TIMER,
        .duty = 0,
        .hpoint = 0,
    };
    if (ledc_timer_config(&t) == ESP_OK && ledc_channel_config(&c) == ESP_OK &&
        ledc_fade_func_install(0) == ESP_OK) {
        s_ok = true;
        ESP_LOGI(TAG, "PWM on GPIO%d, %d Hz", CONFIG_DESKCLOCK_BL_GPIO, BL_FREQ_HZ);
    } else {
        ESP_LOGE(TAG, "LEDC init failed");
    }
#endif
}

void backlight_set(int percent, int fade_ms)
{
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    if (!s_ok || percent == s_percent) {
        return;
    }
    s_percent = percent;
    /* perceptual curve: duty ~ percent^2, with 1 % still faintly visible */
    uint32_t duty = (uint32_t)((percent * percent * BL_MAX + 5000) / 10000);
    if (percent > 0 && duty == 0) duty = 1;
    if (fade_ms > 0) {
        ledc_set_fade_with_time(LEDC_LOW_SPEED_MODE, BL_CHANNEL, duty, fade_ms);
        ledc_fade_start(LEDC_LOW_SPEED_MODE, BL_CHANNEL, LEDC_FADE_NO_WAIT);
    } else {
        ledc_set_duty(LEDC_LOW_SPEED_MODE, BL_CHANNEL, duty);
        ledc_update_duty(LEDC_LOW_SPEED_MODE, BL_CHANNEL);
    }
}

int backlight_get(void)
{
    return s_percent < 0 ? 0 : s_percent;
}
