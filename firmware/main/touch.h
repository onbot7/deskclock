#pragma once
#include <stdint.h>

/* Capacitive foil pad on GPIO32 (touch channel 9). */
void touch_init(void);
void touch_start_task(void);

/* live diagnostics for /status (tune the threshold from real numbers) */
uint16_t touch_raw(void);
uint16_t touch_baseline(void);
uint32_t touch_taps(void);
