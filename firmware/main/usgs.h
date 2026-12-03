#pragma once

#include <stdbool.h>

/* One-time init of the shared quake publish lock. Must run before either the
 * WebSocket push task or the slow fallback poll can publish. */
void quake_init(void);

/* Slow fallback: fetch USGS + EMSC + GFZ catalogues, merge by time/place and
 * update the quake slide / INTERRUPT. Returns true if at least one source
 * answered. EMSC standing-order push (emsc_push.c) is the primary source. */

/* Events pushed by the phone / Linux app (USGS, EMSC). */
bool quake_ingest_app(const char *json, int len);

/* Every few seconds from the net task: restores the last quake after a reboot
 * (once the clock has the time) and keeps age_s current. */
void quake_tick(void);
/* true while an app has pushed within the last 15 min (GFZ poll paused) */

/* Feed one EMSC standing-order Feature (or FeatureCollection) to the same
 * publisher. Never moves the slide backwards to an older event. */

/* Haversine distance in km. */
double geo_distance_km(double lat1, double lon1, double lat2, double lon2);
