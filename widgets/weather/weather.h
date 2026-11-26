#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include "esp_err.h"

/*
 * Weather widget, internal interface between its parts:
 *   weather.c          service: forecast fetching (Open-Meteo) for the shared location,
 *                      and the serial console command "weather"
 *   weather_text.c     WMO code descriptions
 *   weather_card.c     the dashboard card and the widget descriptor
 *   weather_settings.c settings group and the Settings card
 *   preview.c          mock data for the simulator's screenshots
 *
 * The place comes from the location component (location.*), set in Settings > Location.
 */

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    WEATHER_METRIC = 0,         /* degC, m/s */
    WEATHER_IMPERIAL,           /* degF, mph */
} weather_units_t;

/** Settings (keys weather.*). */
typedef struct {
    uint8_t  units;                             /* weather_units_t */
    uint16_t refresh_min;
} weather_cfg_t;

void weather_settings(weather_cfg_t *out);

#define WEATHER_DAYS 4          /* today + the next three days */

typedef struct {
    char  date[11];             /* "YYYY-MM-DD" in the location's time zone */
    int   code;                 /* WMO weather code, see weather_code_text() */
    float tmax;
    float tmin;
    int   precip_pct;           /* max precipitation probability, -1 if unknown */
} weather_day_t;

typedef struct {
    time_t updated;             /* when the data was fetched (system time) */
    char   place[64];           /* "Stockholm, Sweden" */
    bool   imperial;            /* false: degC and m/s, true: degF and mph */
    float  temp;
    float  feels_like;
    float  wind;
    int    code;                /* WMO weather code */
    bool   is_day;
    weather_day_t day[WEATHER_DAYS];    /* [0] = today */
} weather_data_t;

/** Start the background task: fetches whenever the network is ready, then every weather.refresh_min. */
esp_err_t weather_start(void);

/** Copy the latest data. Returns false if nothing has been fetched yet. */
bool weather_get(weather_data_t *out);

/** Fetch again now (e.g. user request). Also happens when a weather.* or location.* setting changes. */
void weather_refresh(void);

/** English description of a WMO weather code ("Light rain"). */
const char *weather_code_text(int code);

/* Glue between the parts */
struct ui_settings_page;
extern const struct ui_settings_page weather_settings_page;
void weather_card_push(void);                   /* hand the latest data to the card */
void weather_console(void);                     /* register the console command */

#ifdef __cplusplus
}
#endif
