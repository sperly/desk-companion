#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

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

#define WEATHER_SEARCH_MAX 10

/** One candidate returned by weather_search(). */
typedef struct {
    char     name[40];          /* "Göteborg" */
    char     region[40];        /* first-level region, e.g. "Västra Götaland", may be empty */
    char     country[32];       /* "Sweden" */
    char     cc[3];             /* "SE" */
    double   lat;
    double   lon;
    uint32_t population;        /* 0 if unknown */
} weather_place_t;

/** Start the background task: fetches whenever the network is ready, then every weather.refresh_min. */
esp_err_t weather_init(void);

/** Copy the latest data. Returns false if nothing has been fetched yet. */
bool weather_get(weather_data_t *out);

/** Fetch again now (e.g. user request). Also happens automatically when a weather.* setting changes. */
void weather_refresh(void);

/**
 * @brief Search places by name (type-ahead, 2+ characters), limited to the country in weather.country.
 *
 * Blocks while it queries Open-Meteo (a second or two). Call it from the console or UI task,
 * not from the LVGL thread.
 *
 * @param[out] out    room for max entries
 * @param[out] found  number of results (0 = nothing matches)
 */
esp_err_t weather_search(const char *query, weather_place_t *out, size_t max, size_t *found);

/** Use this place: stores its exact position, name and refetches. */
esp_err_t weather_select(const weather_place_t *place);

/** Short display name for a place ("Göteborg, Västra Götaland"), country added when outside weather.country. */
void weather_place_label(const weather_place_t *place, char *out, size_t out_size);

/** English description of a WMO weather code ("Light rain"). */
const char *weather_code_text(int code);

#ifdef __cplusplus
}
#endif
