#pragma once

/*
 * The device's location: one place, set once in Settings (or with the "location"
 * console command), used by every widget that needs a position (weather, sun, moon).
 *
 * Settings (group "location"):
 *   location.name     the place's name, e.g. "Göteborg, Västra Götaland"
 *   location.country  2-letter country filter for the place search ("" = worldwide)
 *   location.coords   "lat,lon,name", stored by a pick from the search (hidden)
 *
 * A name typed by hand (console, DESK.CFG) is looked up once the network is up, and
 * the coordinates found are stored, so they are known at the next start without network.
 * Changes are announced as settings changes: settings_add_listener("location.", ...).
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define LOCATION_NAME_MAX   48
#define LOCATION_COORDS_MAX 72
#define LOCATION_SEARCH_MAX 10

/** The current location. */
typedef struct {
    bool   valid;               /* lat/lon are known */
    double lat;                 /* degrees, north positive */
    double lon;                 /* degrees, east positive */
    char   name[LOCATION_NAME_MAX];     /* display name, "" when not set */
} location_t;

/** One candidate returned by location_search(). */
typedef struct {
    char     name[40];          /* "Göteborg" */
    char     region[40];        /* first-level region, e.g. "Västra Götaland", may be empty */
    char     country[32];       /* "Sweden" */
    char     cc[3];             /* "SE" */
    double   lat;
    double   lon;
    uint32_t population;        /* 0 if unknown */
} location_place_t;

/** Start the task that looks up a typed name once the network is ready. */
esp_err_t location_start(void);

/** The current location, without network access. Returns out->valid. */
bool location_get(location_t *out);

/**
 * Make sure the coordinates are known: looks the name up if needed (blocks for a
 * second or two, needs the network). ESP_ERR_NOT_FOUND if no place has that name.
 */
esp_err_t location_resolve(void);

/**
 * @brief Search places by name (2+ characters), limited to the country in location.country.
 * Blocks while it queries Open-Meteo. Call it from a task of its own, not the LVGL task.
 */
esp_err_t location_search(const char *query, location_place_t *out, size_t max, size_t *found);

/** Use this place: stores its exact position and name. */
esp_err_t location_select(const location_place_t *place);

/** Short display name ("Göteborg, Västra Götaland"); the country is added when outside location.country. */
void location_place_label(const location_place_t *place, char *out, size_t out_size);

/** Register the "location" console command. */
void location_console(void);

#ifdef __cplusplus
}
#endif
