/* Host tests for main/feeds/feeds_util.c (run.sh builds with ASan/UBSan). */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "cJSON.h"
#include "feeds_util.h"

static void test_utf8_copy(void)
{
    char b[8];
    assert(utf8_copy(b, sizeof b, "abc") == 3 && !strcmp(b, "abc"));
    assert(utf8_copy(b, sizeof b, "Кино") == 6 && !strcmp(b, "Кин"));   /* 7 bytes would split 'о' */
    assert(utf8_copy(b, 1, "x") == 0 && b[0] == 0);
    assert(utf8_copy(b, sizeof b, "") == 0 && b[0] == 0);
    assert(utf8_copy(b, sizeof b, "abcdefghij") == 7 && !strcmp(b, "abcdefg"));
}

static void test_dates(void)
{
    assert(days_from_civil(1970, 1, 1) == 0);
    assert(days_from_civil(2026, 12, 11) == 20798);
    assert(days_from_civil(2024, 2, 29) == 19782);
    int d;
    assert(parse_date("2026-12-11", &d) && d == 20798);
    assert(parse_date("2024-02-29", &d));
    assert(!parse_date("2026-02-30", &d) && !parse_date("11-12-2026", &d));
    assert(!parse_date("2025-02-29", &d) && !parse_date("2026-13-01", &d));
    assert(!parse_date("2026-12-11x", &d) && !parse_date("", &d) && !parse_date(NULL, &d));
}

static void test_json(void)
{
    cJSON *o = cJSON_Parse("{\"p\":1.5,\"n\":null,\"s\":\"hi\",\"k\":\"Кинотеатр\"}");
    double v;
    assert(json_num(o, "p", &v) && v == 1.5 && !json_num(o, "n", &v) && !json_num(o, "x", &v));
    assert(!json_num(o, "s", &v));
    char b[8];
    assert(json_str(o, "s", b, sizeof b) && !strcmp(b, "hi"));
    assert(!json_str(o, "p", b, sizeof b) && !json_str(o, "x", b, sizeof b));
    assert(json_str(o, "k", b, sizeof b) && !strcmp(b, "Кин"));
    cJSON_Delete(o);
}

int main(void)
{
    test_utf8_copy();
    test_dates();
    test_json();
    puts("test_util: OK");
    return 0;
}
