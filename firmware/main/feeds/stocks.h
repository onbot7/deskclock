#pragma once
/* Market quotes pushed by the apps (POST /stocks) for markets cards. Pure C,
 * host-tested by firmware/test/feeds/test_stocks.c. */
#include <stddef.h>
#include <stdint.h>
#include "cards.h"

#define STK_PTS 32
#define STK_MAX CARD_SYM_MAX

typedef struct {
    char sym[16];
    char name[24];
    char cur[4];          /* "USD", "GBp" (pence), "JPY", "EUR", "INR", ... */
    float price, prev;    /* prev = previous close */
    int64_t ts;           /* quote time, epoch s */
    uint8_t npts;
    float pts[STK_PTS];   /* today's closes, oldest first */
} stk_quote_t;

/* {"quotes":[{"sym","name","cur","price","prev","ts","pts":[...]}]}. Quotes
 * without sym/price/prev are skipped; nulls in pts are dropped, then longer
 * series are thinned to every k-th point. Returns the count (at most max), or
 * -1 for bad JSON. */
/* Consumes json: the pts arrays are read out and blanked in place. */
int stocks_parse(char *json, stk_quote_t *out, int max);

/* Bit i set when card symbol i has a quote at/above its "above" or at/below
 * its "below" threshold. */
int stocks_alerts(const card_t *c, const stk_quote_t *q, int n);

/* "$7,297.49", "103.95p", "¥3,384", "€195.64", "₹1,382.60", "12.50 CHF". */
void stocks_fmt_price(char *buf, size_t cap, float v, const char *cur);

/* The pieces, for the big price: prefix ("$", "" ...), number, suffix. */
const char *stocks_cur_prefix(const char *cur);
const char *stocks_cur_suffix(const char *cur);
void stocks_fmt_number(char *buf, size_t cap, float v, const char *cur);
