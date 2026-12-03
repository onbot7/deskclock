#pragma once

#include <stdbool.h>

/* Earthquakes. The clock does not fetch quake data itself: the phone (and
 * the Linux app) fetch USGS and EMSC and push the events to POST /quake. This
 * module merges them, keeps the newest, and drives the quake slide and the
 * full-screen alert. */

/* One-time init of the shared quake publish lock. Call before any push. */
void quake_init(void);

/* Events pushed by the phone / Linux app (USGS, EMSC). Never moves the slide
 * backwards to an older event. */
bool quake_ingest_app(const char *json, int len);

/* Every few seconds from the net task: restores the last quake after a reboot
 * (once the clock has the time) and keeps age_s current. */
void quake_tick(void);

/* Haversine distance in km. */
double geo_distance_km(double lat1, double lon1, double lat2, double lon2);
