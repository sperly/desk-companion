#pragma once

/*
 * World clock widget, internal interface between its parts:
 *   worldclock.c           the card and the widget descriptor
 *   worldclock_tz.c        the city list and POSIX time zone rules
 *   worldclock_settings.c  the settings group and the city picker sheet
 *   preview.c              mock settings for the simulator's screenshots
 */

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

#define WORLDCLOCK_SLOTS 3

typedef struct {
    const char *name;           /* "New York" */
    const char *tz;             /* POSIX TZ rule, e.g. "EST5EDT,M3.2.0,M11.1.0" */
} worldclock_city_t;

extern const worldclock_city_t worldclock_cities[];
extern const char *worldclock_city_names[];           /* for the ENUM settings, NULL-terminated */
extern const int worldclock_city_count;
void worldclock_names_fill(void);

/**
 * Seconds to add to UTC for local time in a POSIX TZ zone at `t`, with daylight
 * saving time applied. Does not touch the process's TZ. false if the rule does not parse.
 */
bool worldclock_tz_offset(const char *tz, time_t t, int32_t *offset_s, bool *dst);

/** Days since 1970-01-01 of a calendar date. */
int64_t worldclock_days(int y, int m, int d);

/** Settings (keys worldclock.*): city index per slot. */
typedef struct {
    uint8_t city[WORLDCLOCK_SLOTS];
} worldclock_cfg_t;

void worldclock_settings(worldclock_cfg_t *out);

struct ui_settings_page;
extern const struct ui_settings_page worldclock_settings_page;
