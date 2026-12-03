#pragma once
/* App-built cards (slides 9-12): message or stocks. Pure C, host-tested by
 * firmware/test/feeds/test_cards.c. */
#include <stdbool.h>
#include <stdint.h>
#include "cJSON.h"

#define CARD_MAX 4
#define CARD_SYM_MAX 6      /* markets: one large + five rows */

typedef enum { CARD_MESSAGE = 0, CARD_STOCKS = 1 } card_type_t;
typedef enum { CARD_SMALL = 0, CARD_MEDIUM = 1, CARD_LARGE = 2 } card_size_t;

typedef struct {
    bool enabled;
    uint8_t type;            /* card_type_t */
    char title[24];
    uint8_t days;            /* bit0 = Monday .. bit6 = Sunday; 0x7F = every day */
    uint8_t from_h, to_h;    /* shown when from_h <= hour < to_h (wraps midnight); equal = all day */
    uint16_t dwell_s;        /* 3..120 */
    char led[16];            /* ring effect while shown; "" = leave the ring alone */
    int32_t color;           /* -1 = accent (black background), else 0xRRGGBB background */
    bool wall_bg;            /* message: wallpaper background instead of solid */
    struct {
        char text[160];
        char footer[40];
        uint8_t size;        /* card_size_t */
        uint8_t align;       /* 0 left, 1 center */
        char icon[8];        /* one icon_24 glyph (UTF-8) or "" */
        int64_t received;    /* epoch s the clock got this text; set by the store */
    } msg;
    struct {
        char sym[CARD_SYM_MAX][16];
        uint8_t nsym;
        bool redgreen;       /* green/red change, else accent */
        uint8_t refresh_min; /* 1..60, read by the apps */
        float above[CARD_SYM_MAX], below[CARD_SYM_MAX];   /* 0 = no alert */
    } stk;
} card_t;

/* {"cards":[{...}],"popup":0}. Returns the count, or -1 when the JSON is bad,
 * any card is invalid, or there are more than max. *popup = the index of the
 * card to show now, or -1 (must name one of the cards sent). */
int cards_parse(const char *json, card_t *out, int max, int *popup);

/* Enabled, weekday allowed (0 = Monday) and hour inside [from_h, to_h). */
bool card_visible(const card_t *c, int weekday_mon0, int hour);

cJSON *cards_to_json(const card_t *c, int n);
