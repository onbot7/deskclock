/* Host tests for main/feeds/songmap.c */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "songmap.h"

static songmap_t m;

int main(void)
{
    assert(songmap_parse("s=0:0,12000:2,18000:1&l=12000,15500,18000", &m));
    assert(m.nsec == 3 && m.sec_ms[1] == 12000 && m.sec_key[2] == 1);
    assert(m.nlines == 3 && m.line_ms[1] == 15500);
    assert(songmap_section_at(&m, 0) == 0);
    assert(songmap_section_at(&m, 11999) == 0);
    assert(songmap_section_at(&m, 12000) == 1);
    assert(songmap_section_at(&m, 99999) == 2);
    assert(songmap_line_at(&m, 11000) == -1);       /* before the first line */
    assert(songmap_line_at(&m, 16000) == 1);

    /* optional tempo and grid offset */
    assert(songmap_parse("s=0:2&l=1000,3000&b=120.5&o=250", &m));
    assert(m.bpm > 120.4f && m.bpm < 120.6f && m.beat_ofs_ms == 250 && m.nlines == 2);
    assert(songmap_parse("s=0:2&l=&b=96", &m) && m.bpm == 96.0f && m.beat_ofs_ms == 0);
    assert(songmap_parse("s=0:0&l=", &m) && m.bpm == 0.0f);
    assert(!songmap_parse("s=0:2&l=&b=900", &m));             /* not a tempo */

    assert(!songmap_parse("garbage", &m));
    assert(!songmap_parse("s=0:0,5000&l=1", &m));            /* section without key */
    assert(!songmap_parse("s=9000:2,1000:1&l=", &m));        /* not in order */
    assert(songmap_parse("s=0:0&l=", &m) && m.nlines == 0);  /* no lines is fine */
    /* too many sections: refused rather than cut */
    char big[2048] = "s=";
    for (int i = 0; i < SONG_MAX_SECTIONS + 1; i++) {
        char b[24];
        snprintf(b, sizeof b, "%s%d:1", i ? "," : "", i * 1000);
        strcat(big, b);
    }
    strcat(big, "&l=");
    assert(!songmap_parse(big, &m));
    /* beat grid */
    uint32_t since, per;
    int32_t k;
    assert(!songmap_beat(0.0f, 0, 1000, &since, &per, &k));
    assert(songmap_beat(120.0f, 250, 250, &since, &per, &k) && since == 0 && per == 500 && k == 0);
    assert(songmap_beat(120.0f, 250, 1000, &since, &per, &k) && since == 250 && k == 1);
    assert(songmap_beat(120.0f, 250, 0, &since, &per, &k) && since == 250 && k == -1);   /* before the phase */
    assert(songmap_beat(120.0f, 250, -260, &since, &per, &k) && since == 490 && k == -2);
    /* exact period: 123 BPM after 10 minutes is still on the grid */
    assert(songmap_beat(123.0f, 0, 600000, &since, &per, &k) && per == 488 && k == 1230 && since == 0);
    puts("test_songmap: OK");
    return 0;
}
