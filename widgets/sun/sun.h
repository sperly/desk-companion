#pragma once

/*
 * Sun widget, internal interface:
 *   sun.c       the card, its settings and the widget descriptor
 *   sun_calc.c  sun position and rise/set times (NOAA approximations, about a minute)
 *   preview.c   nothing: the screenshots use the fixed time and the preview location
 */

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

/* Sun elevations that bound the light phases, in degrees. */
#define SUN_RISE_SET   (-0.833)     /* upper limb on the horizon, with refraction */
#define SUN_GOLDEN_TOP 6.0          /* golden hour: from -4 to +6 degrees */
#define SUN_BLUE_TOP   (-4.0)       /* blue hour: from -6 to -4 degrees */
#define SUN_BLUE_LOW   (-6.0)

typedef struct {
    bool   up_all_day;              /* the sun never goes below this elevation that day */
    bool   down_all_day;            /* ... or never reaches it */
    time_t rise;                    /* crossing upwards (valid when neither flag is set) */
    time_t set;                     /* crossing downwards */
} sun_cross_t;

/** Days since 1970-01-01 of a calendar date. */
int64_t sun_days(int y, int m, int d);

/** When the sun crosses `elevation` degrees on a date (UTC day), at lat/lon degrees. */
sun_cross_t sun_crossing(int y, int m, int d, double lat, double lon, double elevation);

/** Sun elevation in degrees at time t. */
double sun_elevation(time_t t, double lat, double lon);
