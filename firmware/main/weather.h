#pragma once

#include <stdbool.h>

/* Both return true when the state was updated. They never clear old data on
 * failure — a stale reading beats a blank slide. */
bool weather_poll_forecast(void);
bool weather_poll_aqi(void);

const char *weather_condition_text(int code);
/* true when the WMO code is a precipitation type (rain/snow/showers) */
bool weather_code_is_precip(int code);
