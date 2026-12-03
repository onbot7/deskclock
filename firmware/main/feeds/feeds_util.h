#pragma once
/* Small pure helpers shared by the feed parsers (countdown, cards, stocks, pc).
 * No ESP-IDF dependencies: host-tested by firmware/test/feeds/run.sh. */
#include <stdbool.h>
#include <stddef.h>
#include "cJSON.h"

/* Copies at most cap-1 bytes of src without splitting a UTF-8 sequence;
 * always NUL-terminates (when cap > 0). Returns the bytes copied. */
size_t utf8_copy(char *dst, size_t cap, const char *src);

/* String member into dst via utf8_copy. False if missing or not a string. */
bool json_str(const cJSON *o, const char *key, char *dst, size_t cap);

/* Number member. False if missing, not a number, or not finite. */
bool json_num(const cJSON *o, const char *key, double *out);

/* Days since 1970-01-01 for a proleptic Gregorian date. */
int days_from_civil(int y, int m, int d);

/* "YYYY-MM-DD" (exactly) into days since the epoch; false if malformed or
 * the day does not exist in that month. */
bool parse_date(const char *iso, int *days);
