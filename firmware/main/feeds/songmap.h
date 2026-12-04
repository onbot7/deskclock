#pragma once
/* A song's shape from its synced lyrics (built on the phone, util/SongMap.kt):
 * sections with a colour key (0 intro/break, 1 chorus, 2.. verses) and the
 * start of each lyric line. Body of POST /media/map:
 *   s=ms:key,ms:key,...&l=ms,ms,...[&b=bpm[&o=ms]]   (times ascending)
 * b: the track's tempo when known, o: where the beat grid starts (aligned
 * by the phone to the lyric lines).
 * Host-tested by test_songmap.c. */
#include <stdbool.h>
#include <stdint.h>

#define SONG_MAX_SECTIONS 48
#define SONG_MAX_LINES 160

typedef struct {
    uint32_t sec_ms[SONG_MAX_SECTIONS];
    uint8_t sec_key[SONG_MAX_SECTIONS];
    int nsec;
    uint32_t line_ms[SONG_MAX_LINES];
    int nlines;
    float bpm;                  /* 0 = unknown */
    uint32_t beat_ofs_ms;
} songmap_t;

bool songmap_parse(const char *body, songmap_t *out);
int songmap_section_at(const songmap_t *m, uint32_t pos_ms);   /* -1 before the first */
int songmap_line_at(const songmap_t *m, uint32_t pos_ms);      /* -1 before the first */

/* Beat grid: beats at phase_ms + k * 60000 / bpm for every integer k (also
 * before phase_ms). At pos_ms: ms since the last beat, the rounded period and
 * the beat's index k (negative before the phase). False if bpm <= 0. The
 * phase uses the exact period: a whole-ms one drifts a beat off within
 * minutes (123 BPM = 487.8 ms). */
bool songmap_beat(float bpm, int64_t phase_ms, int64_t pos_ms, uint32_t *since_ms, uint32_t *period_ms,
                  int32_t *index);
