#pragma once
#include <stdint.h>

/* Restart bookkeeping: reset reason of this boot, plus boot and crash counts
 * kept in NVS. Call diag_init() once after nvs_flash_init(). */
void diag_init(void);
const char *diag_reset_str(void);
uint32_t diag_boots(void);
uint32_t diag_crashes(void);
