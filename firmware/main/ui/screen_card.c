#include "ui_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "config.h"
#include "feeds_store.h"

/* Slides 9-12: one app-built card each, on the shared dimmed wallpaper (or a
 * solid colour when the card sets one).
 *   Message: the text centred in the free space; a bottom row with the
 *            footer (left) and the date/time the clock got it (right).
 *   Markets: first symbol large (price, change, antialiased day chart),
 *            up to six more as rows down to the bottom edge.
 * The slide redraws only when the card or the quotes change. */

#define CH_W 216
#define CH_H 34
#define ROWS (CARD_SYM_MAX - 1)
#define ROW_Y0 198
#define ROW_H 24
#define TEXT_TOP 60             /* message text area: TEXT_TOP .. TEXT_BOT */
#define TEXT_BOT 272


struct card_slide {
    int index;
    lv_obj_t *solid;            /* custom colour background (above the backdrop) */
    lv_obj_t *kicker, *stamp, *text, *rule, *footer;
    lv_obj_t *pre, *num, *suf, *chg, *chart, *rule2;
    lv_obj_t *row_sym[ROWS], *row_px[ROWS], *row_pct[ROWS];
    lv_point_precise_t chart_pts[STK_PTS];   /* lv_line keeps a pointer to these */
    uint32_t gen, qgen;
    bool drawn;
};

static const stk_quote_t *find(const stk_quote_t *q, int n, const char *sym)
{
    for (int i = 0; i < n; i++) {
        if (strcmp(q[i].sym, sym) == 0) {
            return &q[i];
        }
    }
    return NULL;
}

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *f, uint32_t color, int x, int y)
{
    lv_obj_t *l = lv_label_create(parent);
    theme_style_label(l, f, color);
    lv_obj_set_pos(l, x, y);
    lv_label_set_text(l, "");
    return l;
}

static void hide(lv_obj_t *o, bool h)
{
    if (h) {
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
    }
}

static card_slide_t *create(lv_obj_t *parent, int index)
{
    card_slide_t *s = calloc(1, sizeof(*s));
    if (!s) {
        return NULL;
    }
    s->index = index;

    s->solid = lv_obj_create(parent);
    lv_obj_remove_style_all(s->solid);
    lv_obj_set_size(s->solid, SCREEN_W, SCREEN_H);
    lv_obj_set_style_bg_opa(s->solid, LV_OPA_COVER, 0);
    lv_obj_add_flag(s->solid, LV_OBJ_FLAG_HIDDEN);

    s->kicker = theme_kicker(parent, 12, 56, "");
    s->text = label(parent, &title_24, C_TEXT, 12, TEXT_TOP);
    lv_obj_set_width(s->text, SCREEN_W - 24);
    lv_label_set_long_mode(s->text, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_max_height(s->text, TEXT_BOT - TEXT_TOP, 0);
    s->rule = theme_line(parent, 12, 280, SCREEN_W - 24, C_LINE);
    s->footer = label(parent, &small_14, C_MUTED, 12, 288);
    lv_obj_set_width(s->footer, 120);
    lv_label_set_long_mode(s->footer, LV_LABEL_LONG_DOT);
    /* message: received date/time, bottom right beside the footer */
    s->stamp = theme_kicker(parent, 12, 291, "");
    lv_obj_set_width(s->stamp, SCREEN_W - 24);
    lv_obj_set_style_text_align(s->stamp, LV_TEXT_ALIGN_RIGHT, 0);

    s->num = label(parent, &num_48, C_TEXT, 12, 80);
    s->pre = label(parent, &title_24, C_TEXT, 12, 96);
    s->suf = label(parent, &title_24, C_TEXT, 12, 96);
    s->chg = label(parent, &body_18, C_TEXT, 12, 128);
    /* antialiased polyline (the SW renderer smooths line edges); replaces a
     * 1-bit canvas whose steps looked jagged */
    s->chart = lv_line_create(parent);
    lv_obj_set_pos(s->chart, 12, 152);
    lv_obj_set_size(s->chart, CH_W, CH_H);
    lv_obj_set_style_line_width(s->chart, 2, 0);
    lv_obj_set_style_line_rounded(s->chart, true, 0);
    s->rule2 = theme_line(parent, 12, 192, SCREEN_W - 24, C_LINE);
    for (int i = 0; i < ROWS; i++) {
        int y = ROW_Y0 + i * ROW_H;
        s->row_sym[i] = label(parent, &body_18, C_TEXT, 12, y);
        lv_obj_set_width(s->row_sym[i], 76);
        lv_label_set_long_mode(s->row_sym[i], LV_LABEL_LONG_DOT);
        s->row_px[i] = label(parent, &body_18, C_TEXT, 88, y);
        lv_obj_set_width(s->row_px[i], 86);
        lv_obj_set_style_text_align(s->row_px[i], LV_TEXT_ALIGN_RIGHT, 0);
        s->row_pct[i] = label(parent, &small_14, C_MUTED, 174, y + 3);
        lv_obj_set_width(s->row_pct[i], 54);
        lv_obj_set_style_text_align(s->row_pct[i], LV_TEXT_ALIGN_RIGHT, 0);
    }
    return s;
}

card_slide_t *card1_create(lv_obj_t *parent) { return create(parent, 0); }
card_slide_t *card2_create(lv_obj_t *parent) { return create(parent, 1); }
card_slide_t *card3_create(lv_obj_t *parent) { return create(parent, 2); }
card_slide_t *card4_create(lv_obj_t *parent) { return create(parent, 3); }

static void show_set(card_slide_t *s, bool stocks)
{
    lv_obj_t *msg[] = { s->stamp, s->text, s->rule, s->footer };
    hide(s->kicker, !stocks);
    lv_obj_t *stk[] = { s->pre, s->num, s->suf, s->chg, s->chart, s->rule2 };
    for (size_t i = 0; i < sizeof(msg) / sizeof(msg[0]); i++) {
        hide(msg[i], stocks);
    }
    for (size_t i = 0; i < sizeof(stk) / sizeof(stk[0]); i++) {
        hide(stk[i], !stocks);
    }
    for (int i = 0; i < ROWS; i++) {
        hide(s->row_sym[i], true);
        hide(s->row_px[i], true);
        hide(s->row_pct[i], true);
    }
}

static void set_background(card_slide_t *s, const card_t *c)
{
    if (c->color >= 0) {
        lv_obj_set_style_bg_color(s->solid, theme_color((uint32_t)c->color), 0);
        hide(s->solid, false);
    } else {
        hide(s->solid, true);       /* the dimmed wallpaper shows through */
    }
}

static void draw_message(card_slide_t *s, const card_t *c)
{
    static const lv_font_t *const fonts[] = { &small_14, &body_18, &title_24 };
    show_set(s, false);
    set_background(s, c);

    if (c->msg.received > 0) {
        static const char *const mon[] = { "JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                                           "JUL", "AUG", "SEP", "OCT", "NOV", "DEC" };
        time_t t = (time_t)c->msg.received;
        struct tm tm;
        localtime_r(&t, &tm);
        ui_label_fmt(s->stamp, "%d %s \xC2\xB7 %02d:%02d", tm.tm_mday, mon[tm.tm_mon],
                              tm.tm_hour, tm.tm_min);
    } else {
        lv_label_set_text(s->stamp, "JUST NOW");
    }

    lv_obj_set_style_text_font(s->text, fonts[c->msg.size % 3], 0);
    lv_obj_set_style_text_align(s->text, c->msg.align ? LV_TEXT_ALIGN_CENTER : LV_TEXT_ALIGN_LEFT, 0);
    lv_label_set_text(s->text, c->msg.text);
    /* centre the text block above the rule; the bottom row (footer left,
     * date/time right) is always there */
    bool foot = c->msg.footer[0] != '\0';
    int bottom = TEXT_BOT;
    lv_obj_update_layout(s->text);
    int h = lv_obj_get_height(s->text);
    int y = TEXT_TOP + ((bottom - TEXT_TOP) - h) / 2;
    lv_obj_set_y(s->text, y < TEXT_TOP ? TEXT_TOP : y);

    lv_label_set_text(s->footer, c->msg.footer);
    hide(s->footer, !foot);
}

static uint32_t change_color(const card_t *c, float delta)
{
    if (!c->stk.redgreen) {
        return theme_accent();
    }
    return delta >= 0 ? 0x4CAF50 : 0xE53935;
}

static void draw_chart(card_slide_t *s, const stk_quote_t *q, uint32_t color)
{
    lv_obj_set_style_line_color(s->chart, theme_color(color), 0);
    int n = q->npts;
    if (n < 2) {
        lv_line_set_points(s->chart, s->chart_pts, 0);
        return;
    }
    float lo = q->pts[0], hi = q->pts[0];
    for (int i = 0; i < n; i++) {
        lo = q->pts[i] < lo ? q->pts[i] : lo;
        hi = q->pts[i] > hi ? q->pts[i] : hi;
    }
    float span = hi - lo > 1e-6f ? hi - lo : 1.0f;
    for (int i = 0; i < n; i++) {
        /* sub-pixel coordinates: the line stays smooth between samples;
         * 1 px margin so the 2 px stroke is not clipped */
        s->chart_pts[i].x = (lv_value_precise_t)(1 + (float)i * (CH_W - 3) / (n - 1));
        s->chart_pts[i].y = (lv_value_precise_t)(CH_H - 2 - (q->pts[i] - lo) / span * (CH_H - 3));
    }
    lv_line_set_points(s->chart, s->chart_pts, (uint32_t)n);
}

static void draw_stocks(card_slide_t *s, const card_t *c)
{
    static stk_quote_t q[STK_MAX];
    int n = feeds_stocks_get(q, STK_MAX);
    show_set(s, true);
    set_background(s, c);

    const stk_quote_t *big = NULL;
    int first = -1;
    for (int i = 0; i < c->stk.nsym && !big; i++) {
        big = find(q, n, c->stk.sym[i]);
        first = i;
    }
    if (!big) {
        lv_label_set_text(s->kicker, "WAITING FOR PRICES");
        hide(s->chart, true);
        return;
    }
    char name[24];
    snprintf(name, sizeof(name), "%s", big->name[0] ? big->name : big->sym);
    for (char *p = name; *p; p++) {
        if (*p >= 'a' && *p <= 'z') *p = (char)(*p - 'a' + 'A');
    }
    time_t t = (time_t)big->ts;
    struct tm tm;
    localtime_r(&t, &tm);
    ui_label_fmt(s->kicker, "%s \xC2\xB7 %02d:%02d", name, tm.tm_hour, tm.tm_min);

    /* currency symbol (24 px) + digits (48 px) + suffix, bottoms aligned */
    char buf[48];
    stocks_fmt_number(buf, sizeof(buf), big->price, big->cur);
    lv_label_set_text(s->pre, stocks_cur_prefix(big->cur));
    lv_label_set_text(s->num, buf);
    lv_label_set_text(s->suf, stocks_cur_suffix(big->cur));
    lv_obj_update_layout(s->pre);
    lv_obj_update_layout(s->num);
    int pw = lv_label_get_text(s->pre)[0] ? lv_obj_get_width(s->pre) + 3 : 0;
    lv_obj_set_x(s->num, 12 + pw);
    int base = lv_obj_get_y(s->num) + lv_obj_get_height(s->num) - 8;   /* digit baseline */
    lv_obj_set_y(s->pre, base - lv_obj_get_height(s->pre) + 4);
    lv_obj_set_pos(s->suf, 12 + pw + lv_obj_get_width(s->num) + 2, base - lv_obj_get_height(s->suf) + 4);

    float d = big->price - big->prev;
    uint32_t col = change_color(c, d);
    char dn[32];
    stocks_fmt_number(dn, sizeof(dn), d < 0 ? -d : d, big->cur);
    char line[64];
    snprintf(line, sizeof(line), "%s %s   %+.2f%%", d >= 0 ? "\xE2\x96\xB2" : "\xE2\x96\xBC", dn,
             (double)(d / big->prev * 100.0f));
    lv_label_set_text(s->chg, line);
    lv_obj_set_style_text_color(s->chg, theme_color(col), 0);
    draw_chart(s, big, col);

    int r = 0;
    for (int i = first + 1; i < c->stk.nsym && r < ROWS; i++) {
        const stk_quote_t *k = find(q, n, c->stk.sym[i]);
        if (!k) {
            continue;
        }
        float kd = k->price - k->prev;
        stocks_fmt_price(buf, sizeof(buf), k->price, k->cur);
        lv_label_set_text(s->row_sym[r], k->sym);
        lv_label_set_text(s->row_px[r], buf);
        snprintf(line, sizeof(line), "%+.2f%%", (double)(kd / k->prev * 100.0f));
        lv_label_set_text(s->row_pct[r], line);
        lv_obj_set_style_text_color(s->row_pct[r], theme_color(c->stk.redgreen ? change_color(c, kd) : C_MUTED), 0);
        hide(s->row_sym[r], false);
        hide(s->row_px[r], false);
        hide(s->row_pct[r], false);
        r++;
    }
}

void card_update(card_slide_t *s, const app_state_t *st)
{
    (void)st;
    if (!s) {
        return;
    }
    uint32_t gen = feeds_cards_gen(), qgen = feeds_stocks_gen();
    if (s->drawn && gen == s->gen && qgen == s->qgen) {
        return;
    }
    card_t c;
    if (!feeds_card_get(s->index, &c)) {
        return;
    }
    s->gen = gen;
    s->qgen = qgen;
    s->drawn = true;
    if (c.type == CARD_MESSAGE) {
        draw_message(s, &c);
    } else {
        draw_stocks(s, &c);
    }
}

bool card_has_data(int index, int weekday_mon0, int hour)
{
    card_t c;
    if (!feeds_card_get(index, &c) || !card_visible(&c, weekday_mon0, hour)) {
        return false;
    }
    if (c.type == CARD_MESSAGE) {
        return true;
    }
    /* markets: only with quotes pushed in the last hour for one of its symbols */
    if (feeds_stocks_age_us() > 3600LL * 1000000) {
        return false;
    }
    for (int i = 0; i < c.stk.nsym; i++) {
        if (feeds_stocks_has(c.stk.sym[i])) {
            return true;
        }
    }
    return false;
}

int card_dwell(int index)
{
    card_t c;
    return feeds_card_get(index, &c) ? c.dwell_s : 5;
}

/* Title for the hub header and the "next" hint, lower-cased (hub_44 is a-z). */
void card_title(int index, char *buf, size_t len)
{
    card_t c;
    if (!feeds_card_get(index, &c)) {
        snprintf(buf, len, "card");
        return;
    }
    snprintf(buf, len, "%s", c.title);
    for (char *p = buf; *p; p++) {
        if (*p >= 'A' && *p <= 'Z') {
            *p = (char)(*p - 'A' + 'a');
        }
    }
}

const char *card_led(int index, char *buf, size_t len)
{
    card_t c;
    buf[0] = '\0';
    if (feeds_card_get(index, &c)) {
        snprintf(buf, len, "%s", c.led);
    }
    return buf;
}
