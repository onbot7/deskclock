/* Host tests for main/feeds/cards.c */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "cards.h"

#define MSG(extra) "{" extra "\"enabled\":true,\"type\":\"message\",\"title\":\"note\",\"days\":127," \
                   "\"from\":0,\"to\":0,\"dwell\":8,\"led\":\"\",\"color\":-1,\"wall_bg\":false," \
                   "\"text\":\"Ship it before Friday.\",\"footer\":\"\",\"size\":\"large\"," \
                   "\"align\":\"left\",\"icon\":\"\"}"
#define STK(extra) "{" extra "\"enabled\":true,\"type\":\"stocks\",\"title\":\"markets\",\"days\":127," \
                   "\"from\":0,\"to\":0,\"dwell\":8,\"led\":\"\",\"color\":-1,\"wall_bg\":false," \
                   "\"symbols\":[\"^GSPC\",\"AAPL\"],\"redgreen\":true,\"refresh\":5," \
                   "\"alerts\":{\"AAPL\":{\"above\":400,\"below\":300}}}"

static card_t c[CARD_MAX];
static int popup;

static int parse(const char *cards, const char *tail)
{
    char buf[4096];
    snprintf(buf, sizeof buf, "{\"cards\":[%s]%s}", cards, tail);
    return cards_parse(buf, c, CARD_MAX, &popup);
}

static void test_parse_ok(void)
{
    assert(parse(MSG("") "," STK(""), "") == 2 && popup == -1);
    assert(c[0].type == CARD_MESSAGE && !strcmp(c[0].msg.text, "Ship it before Friday."));
    assert(c[0].dwell_s == 8 && c[0].days == 127 && c[0].color == -1 && c[0].msg.size == 2);
    assert(c[1].type == CARD_STOCKS && !strcmp(c[1].stk.sym[1], "AAPL") && c[1].stk.nsym == 2);
    assert(c[1].stk.refresh_min == 5 && c[1].stk.redgreen);
    assert(c[1].stk.above[1] == 400.0f && c[1].stk.below[1] == 300.0f && c[1].stk.above[0] == 0.0f);
    assert(parse(MSG(""), ",\"popup\":0") == 1 && popup == 0);
    assert(parse(MSG(""), ",\"popup\":3") == -1);            /* popup must name a sent card */
}

static void test_parse_rejects(void)
{
    assert(parse(STK("\"symbols\":[\"A\",\"B\",\"C\",\"D\",\"E\",\"F\",\"G\"],"), "") == -1);
    assert(parse(STK("\"symbols\":[\"A\",\"B\",\"C\",\"D\",\"E\",\"F\"],"), "") == 1 && c[0].stk.nsym == 6);
    assert(parse(MSG("\"dwell\":1,"), "") == -1);
    assert(parse(MSG("\"days\":0,"), "") == -1);
    assert(parse(MSG("\"size\":\"huge\","), "") == -1);
    assert(parse(MSG("\"align\":\"right\","), "") == -1);
    assert(parse(MSG("\"type\":\"poll\","), "") == -1);
    assert(parse(MSG("\"from\":24,"), "") == -1);
    assert(parse(MSG("\"color\":16777216,"), "") == -1);
    assert(parse(MSG("\"icon\":\"X\","), "") == -1);           /* only glyphs icon_24 has */
    assert(parse(MSG("\"icon\":\"☂\","), "") == 1);
    assert(parse(MSG("") "," MSG("") "," MSG("") "," MSG("") "," MSG(""), "") == -1);  /* 5 > 4 */
    assert(cards_parse("nope", c, CARD_MAX, &popup) == -1);
}

static void test_visible(void)
{
    card_t k = { .enabled = true, .days = 0x1F, .from_h = 0, .to_h = 0 };   /* Mon-Fri, all day */
    assert(card_visible(&k, 0, 12) && card_visible(&k, 4, 12));
    assert(!card_visible(&k, 5, 12) && !card_visible(&k, 6, 12));
    k.days = 0x7F; k.from_h = 22; k.to_h = 6;                               /* overnight */
    assert(card_visible(&k, 2, 23) && card_visible(&k, 2, 3));
    assert(!card_visible(&k, 2, 12) && !card_visible(&k, 2, 6));
    k.from_h = 9; k.to_h = 17;
    assert(card_visible(&k, 2, 9) && !card_visible(&k, 2, 17));
    k.enabled = false;
    assert(!card_visible(&k, 2, 10));
}

static void test_long_cyrillic_text(void)
{
    char text[600] = "";
    for (int i = 0; i < 100; i++) {
        strcat(text, "Ж");                                  /* 200 bytes */
    }
    char extra[700];
    snprintf(extra, sizeof extra, "\"text\":\"%s\",", text);
    char card[1400];
    snprintf(card, sizeof card, MSG("%s"), extra);
    assert(parse(card, "") == 1);
    size_t n = strlen(c[0].msg.text);
    assert(n == 158);                                       /* 79 letters fit in 159 bytes */
}

static void test_roundtrip(void)
{
    assert(parse(MSG("") "," STK(""), "") == 2);
    c[0].msg.received = 1796000000;
    cJSON *j = cards_to_json(c, 2);
    char *s = cJSON_PrintUnformatted(j);
    assert(strstr(s, "\"received\":1796000000") && strstr(s, "\"size\":\"large\"") &&
           strstr(s, "\"symbols\":[\"^GSPC\",\"AAPL\"]") && strstr(s, "\"above\":400"));
    card_t back[CARD_MAX];
    int p;
    assert(cards_parse(s, back, CARD_MAX, &p) == 2 && back[1].stk.below[1] == 300.0f);
    cJSON_free(s);
    cJSON_Delete(j);
}

int main(void)
{
    test_parse_ok();
    test_parse_rejects();
    test_visible();
    test_long_cyrillic_text();
    test_roundtrip();
    puts("test_cards: OK");
    return 0;
}
