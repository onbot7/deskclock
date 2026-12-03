/* Host tests for main/feeds/stocks.c */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"
#include "stocks.h"

static stk_quote_t q[STK_MAX];

/* stocks_parse consumes its input (pts arrays are read out in place) */
static char s_buf[16384];
static int P(const char *json, stk_quote_t *out, int max)
{
    snprintf(s_buf, sizeof s_buf, "%s", json);
    return stocks_parse(s_buf, out, max);
}

/* cJSON allocation tracking: the tree must stay small however many points */
static size_t s_cur, s_peak;
static void *track_malloc(size_t n)
{
    size_t *p = malloc(n + sizeof(size_t));
    *p = n;
    s_cur += n;
    if (s_cur > s_peak) {
        s_peak = s_cur;
    }
    return p + 1;
}
static void track_free(void *v)
{
    if (v) {
        size_t *p = (size_t *)v - 1;
        s_cur -= *p;
        free(p);
    }
}

static void test_parse_memory(void)
{
    static char json[16384];
    strcpy(json, "{\"quotes\":[");
    for (int k = 0; k < STK_MAX; k++) {
        char b[160];
        snprintf(b, sizeof b, "%s{\"sym\":\"S%d\",\"name\":\"say \\\"pts\\\":[9] ok\",\"cur\":\"USD\","
                 "\"price\":1,\"prev\":1,\"ts\":1, \"pts\" : [", k ? "," : "", k);
        strcat(json, b);
        for (int i = 0; i < 96; i++) {
            snprintf(b, sizeof b, "%s%s", i ? ", " : "", i == 5 ? "null" : (char[16]){0});
            if (i != 5) {
                snprintf(b, sizeof b, "%s%d.25", i ? ", " : "", 7000 + k * 100 + i);
            }
            strcat(json, b);
        }
        strcat(json, "]}");
    }
    strcat(json, "]}");
    cJSON_Hooks h = { track_malloc, track_free };
    cJSON_InitHooks(&h);
    s_cur = s_peak = 0;
    int n = stocks_parse(json, q, STK_MAX);
    cJSON_InitHooks(NULL);
    printf("  6 x 96 pts: cJSON peak %zu B\n", s_peak);
    assert(n == STK_MAX);
    assert(s_peak < 4096);
    for (int k = 0; k < STK_MAX; k++) {
        assert(!strcmp(q[k].name, "say \"pts\":[9] ok"));
        /* 95 valid points, every 3rd kept: 0,1,2,3,4,6,... -> idx 0,3,6.. of valid */
        assert(q[k].npts == STK_PTS);
        assert(q[k].pts[0] == 7000.25f + k * 100);
        assert(q[k].pts[1] == 7003.25f + k * 100);
        assert(q[k].pts[2] == 7007.25f + k * 100);    /* the null at 5 is dropped */
    }
}

static void test_parse(void)
{
    int n = P("{\"quotes\":[{\"sym\":\"AAPL\",\"name\":\"Apple\",\"cur\":\"USD\",\"price\":358.54,"
                         "\"prev\":355.58,\"ts\":1796000000,\"pts\":[1,null,3]},"
                         "{\"sym\":\"MSFT\",\"name\":\"Microsoft\",\"cur\":\"USD\",\"price\":492.85,\"ts\":1}]}",
                         q, STK_MAX);
    assert(n == 1);                                   /* MSFT has no prev: skipped */
    assert(!strcmp(q[0].sym, "AAPL") && q[0].npts == 2 && q[0].pts[1] == 3.0f);
    assert(fabsf(q[0].price - 358.54f) < 0.001f && q[0].ts == 1796000000);

    char json[4096] = "{\"quotes\":[{\"sym\":\"X\",\"cur\":\"USD\",\"price\":1,\"prev\":1,\"ts\":1,\"pts\":[";
    for (int i = 0; i < 96; i++) {
        char b[16];
        snprintf(b, sizeof b, "%s%d", i ? "," : "", i);
        strcat(json, b);
    }
    strcat(json, "]}]}");
    assert(P(json, q, STK_MAX) == 1 && q[0].npts == STK_PTS);
    assert(q[0].pts[0] == 0.0f && q[0].pts[STK_PTS - 1] == 93.0f);   /* every 3rd point */

    assert(P("{\"quotes\":[{\"sym\":\"X\",\"price\":null,\"prev\":1,\"ts\":1}]}", q, STK_MAX) == 0);
    assert(P("nope", q, STK_MAX) == -1);
    assert(P("{\"quotes\":3}", q, STK_MAX) == -1);
}

static void test_fmt(void)
{
    char b[32];
    stocks_fmt_price(b, sizeof b, 7297.49f, "USD");   assert(!strcmp(b, "$7,297.49"));
    stocks_fmt_price(b, sizeof b, 103.95f, "GBp");    assert(!strcmp(b, "103.95p"));
    stocks_fmt_price(b, sizeof b, 3384.0f, "JPY");    assert(!strcmp(b, "¥3,384"));
    stocks_fmt_price(b, sizeof b, 195.64f, "EUR");    assert(!strcmp(b, "€195.64"));
    stocks_fmt_price(b, sizeof b, 1382.6f, "INR");    assert(!strcmp(b, "₹1,382.60"));
    stocks_fmt_price(b, sizeof b, 25607.2f, "INR");   assert(!strcmp(b, "₹25,607.20"));
    stocks_fmt_price(b, sizeof b, 1234567.5f, "USD"); assert(!strcmp(b, "$1,234,567.50"));
    stocks_fmt_price(b, sizeof b, 12.5f, "CHF");      assert(!strcmp(b, "12.50 CHF"));
}

static void test_alerts(void)
{
    card_t c = { .type = CARD_STOCKS };
    strcpy(c.stk.sym[0], "^GSPC");
    strcpy(c.stk.sym[1], "AAPL");
    c.stk.nsym = 2;
    c.stk.above[1] = 400.0f;
    c.stk.below[0] = 7000.0f;
    stk_quote_t qq[2] = { { .sym = "AAPL", .price = 401.0f }, { .sym = "^GSPC", .price = 7297.0f } };
    assert(stocks_alerts(&c, qq, 2) == 0x2);
    qq[0].price = 399.0f;
    assert(stocks_alerts(&c, qq, 2) == 0);
    qq[1].price = 6999.0f;
    assert(stocks_alerts(&c, qq, 2) == 0x1);
    assert(stocks_alerts(&c, qq, 0) == 0);
}

int main(void)
{
    test_parse();
    test_parse_memory();
    test_fmt();
    test_alerts();
    puts("test_stocks: OK");
    return 0;
}
