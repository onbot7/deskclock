#include "feeds_util.h"

#include <math.h>
#include <string.h>

size_t utf8_copy(char *dst, size_t cap, const char *src)
{
    if (cap == 0) {
        return 0;
    }
    size_t n = strlen(src);
    if (n > cap - 1) {
        n = cap - 1;
        /* back off over continuation bytes (10xxxxxx) to the lead byte that
         * starts the cut sequence, and drop that whole sequence */
        size_t lead = n;
        while (lead > 0 && ((unsigned char)src[lead] & 0xC0) == 0x80) {
            lead--;
        }
        n = lead;
    }
    memcpy(dst, src, n);
    dst[n] = '\0';
    return n;
}

bool json_str(const cJSON *o, const char *key, char *dst, size_t cap)
{
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(o, key);
    if (!cJSON_IsString(it) || !it->valuestring) {
        return false;
    }
    utf8_copy(dst, cap, it->valuestring);
    return true;
}

bool json_num(const cJSON *o, const char *key, double *out)
{
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(o, key);
    if (!cJSON_IsNumber(it) || !isfinite(it->valuedouble)) {
        return false;
    }
    *out = it->valuedouble;
    return true;
}

/* Howard Hinnant, "chrono-compatible low-level date algorithms". */
int days_from_civil(int y, int m, int d)
{
    y -= m <= 2;
    int era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (unsigned)((153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1);
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (int)doe - 719468;
}

static int month_days(int y, int m)
{
    static const int k[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    bool leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
    return m == 2 && leap ? 29 : k[m - 1];
}

bool parse_date(const char *iso, int *days)
{
    if (!iso || strlen(iso) != 10 || iso[4] != '-' || iso[7] != '-') {
        return false;
    }
    for (int i = 0; i < 10; i++) {
        if (i != 4 && i != 7 && (iso[i] < '0' || iso[i] > '9')) {
            return false;
        }
    }
    int y = (iso[0] - '0') * 1000 + (iso[1] - '0') * 100 + (iso[2] - '0') * 10 + (iso[3] - '0');
    int m = (iso[5] - '0') * 10 + (iso[6] - '0');
    int d = (iso[8] - '0') * 10 + (iso[9] - '0');
    if (m < 1 || m > 12 || d < 1 || d > month_days(y, m)) {
        return false;
    }
    *days = days_from_civil(y, m, d);
    return true;
}
