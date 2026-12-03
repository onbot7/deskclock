#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

void    time_sync_start(void);
/* Local time = UTC + offset_s (no DST rules; the weather poll keeps it
 * current, including DST changes, from the configured city). */
void    time_set_utc_offset(int offset_s);
bool    time_is_synced(void);
int64_t time_epoch(void);
void    time_get_local(struct tm *out);
/* strftime into buf; returns buf */
const char *time_strftime(char *buf, size_t len, const char *fmt);
