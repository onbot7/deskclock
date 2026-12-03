#pragma once

/* Last.fm fallback for now playing. No-op unless a key is configured. */
void lastfm_init(void);
void lastfm_poll(void);
