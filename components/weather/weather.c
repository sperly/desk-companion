/*
 * Weather from Open-Meteo (no API key).
 *
 *  1. weather.location (a city name) is turned into coordinates with the
 *     Open-Meteo geocoding API; the result is cached until the name changes.
 *  2. The forecast API gives current conditions and a daily forecast.
 */

#include "weather.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "cJSON.h"
#include "desk_events.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "net.h"
#include "settings.h"
#include "web.h"

static const char *TAG = "weather";

#define RETRY_MIN_S  30
#define RETRY_MAX_S  600

static weather_data_t s_data;
static bool s_have_data;
static SemaphoreHandle_t s_lock;
static TaskHandle_t s_task;

/* Geocoding cache */
static char s_geo_for[SETTINGS_LOCATION_MAX + 4];
static double s_lat, s_lon;
static char s_place[64];

/* ----------------------------------------------------------------- JSON --- */

static double jnum(const cJSON *obj, const char *name, double fallback)
{
    const cJSON *n = cJSON_GetObjectItemCaseSensitive(obj, name);
    return cJSON_IsNumber(n) ? n->valuedouble : fallback;
}

static const char *jstr(const cJSON *obj, const char *name)
{
    const cJSON *n = cJSON_GetObjectItemCaseSensitive(obj, name);
    return cJSON_IsString(n) && n->valuestring ? n->valuestring : NULL;
}

/* ------------------------------------------------------------- Geocoding --- */

static void utf8_trim(char *s, size_t max)
{
    if (strlen(s) <= max) {
        return;
    }
    size_t n = max;
    while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80) {
        n--;
    }
    s[n] = '\0';
}

/* Normalise weather.country to "SE" style, or "" if it is not two letters. */
static void country_filter(const settings_t *cfg, char out[3])
{
    out[0] = out[1] = out[2] = '\0';
    if (isalpha((unsigned char)cfg->weather_country[0]) && isalpha((unsigned char)cfg->weather_country[1])) {
        out[0] = (char)toupper((unsigned char)cfg->weather_country[0]);
        out[1] = (char)toupper((unsigned char)cfg->weather_country[1]);
    }
}

/* Query the geocoding API. count results are parsed into out. */
static esp_err_t geo_query(const char *name, const char *country, int count, weather_place_t *out, size_t *found)
{
    char enc[3 * SETTINGS_LOCATION_MAX];
    web_url_encode(name, enc, sizeof(enc));
    char url[320];
    int n = snprintf(url, sizeof(url),
                     "https://geocoding-api.open-meteo.com/v1/search?name=%s&count=%d&language=en&format=json", enc, count);
    if (country[0]) {
        snprintf(url + n, sizeof(url) - n, "&countryCode=%s", country);
    }

    *found = 0;
    web_response_t resp;
    ESP_RETURN_ON_ERROR(web_get(url, &resp), TAG, "geocoding request failed");
    esp_err_t err = ESP_FAIL;
    cJSON *root = resp.status == 200 ? cJSON_Parse(resp.body) : NULL;
    if (root) {
        /* No match: the API omits "results" entirely. */
        const cJSON *results = cJSON_GetObjectItemCaseSensitive(root, "results");
        const cJSON *r;
        cJSON_ArrayForEach(r, results) {
            if (*found >= (size_t)count) {
                break;
            }
            weather_place_t *p = &out[*found];
            memset(p, 0, sizeof(*p));
            const char *v;
            strlcpy(p->name, (v = jstr(r, "name")) ? v : "?", sizeof(p->name));
            strlcpy(p->region, (v = jstr(r, "admin1")) ? v : "", sizeof(p->region));
            strlcpy(p->country, (v = jstr(r, "country")) ? v : "", sizeof(p->country));
            strlcpy(p->cc, (v = jstr(r, "country_code")) ? v : "", sizeof(p->cc));
            utf8_trim(p->name, sizeof(p->name) - 1);
            utf8_trim(p->region, sizeof(p->region) - 1);
            utf8_trim(p->country, sizeof(p->country) - 1);
            p->lat = jnum(r, "latitude", 0);
            p->lon = jnum(r, "longitude", 0);
            p->population = (uint32_t)jnum(r, "population", 0);
            (*found)++;
        }
        err = ESP_OK;
    } else {
        ESP_LOGW(TAG, "geocoding HTTP %d", resp.status);
    }
    cJSON_Delete(root);
    web_response_free(&resp);
    return err;
}

void weather_place_label(const weather_place_t *p, char *out, size_t out_size)
{
    settings_t cfg;
    settings_get(&cfg);
    char cc[3];
    country_filter(&cfg, cc);

    size_t n = (size_t)snprintf(out, out_size, "%s", p->name);
    if (p->region[0] && strcmp(p->region, p->name) != 0 && n < out_size) {
        n += (size_t)snprintf(out + n, out_size - n, ", %s", p->region);
    }
    if (strcasecmp(cc, p->cc) != 0 && p->country[0] && n < out_size) {
        snprintf(out + n, out_size - n, ", %s", p->country);
    }
    utf8_trim(out, out_size - 1);
}

esp_err_t weather_search(const char *query, weather_place_t *out, size_t max, size_t *found)
{
    ESP_RETURN_ON_FALSE(query && out && found && max > 0, ESP_ERR_INVALID_ARG, TAG, "bad argument");
    /* Trim blanks; the API needs at least two characters. */
    while (*query == ' ') query++;
    char q[SETTINGS_LOCATION_MAX];
    strlcpy(q, query, sizeof(q));
    for (size_t l = strlen(q); l > 0 && q[l - 1] == ' '; l--) q[l - 1] = '\0';
    ESP_RETURN_ON_FALSE(strlen(q) >= 2, ESP_ERR_INVALID_ARG, TAG, "query too short");
    ESP_RETURN_ON_ERROR(net_wait_ready(5000), TAG, "network not ready");

    settings_t cfg;
    settings_get(&cfg);
    char cc[3];
    country_filter(&cfg, cc);
    return geo_query(q, cc, max < WEATHER_SEARCH_MAX ? (int)max : WEATHER_SEARCH_MAX, out, found);
}

esp_err_t weather_select(const weather_place_t *p)
{
    ESP_RETURN_ON_FALSE(p, ESP_ERR_INVALID_ARG, TAG, "no place");
    char label[SETTINGS_LOCATION_MAX];
    weather_place_label(p, label, sizeof(label));
    char coords[SETTINGS_COORDS_MAX];
    snprintf(coords, sizeof(coords), "%.4f,%.4f,%s", p->lat, p->lon, label);
    /* The task debounces these two changes into one refetch. */
    ESP_RETURN_ON_ERROR(settings_set_value("weather.coords", coords), TAG, "coords");
    ESP_RETURN_ON_ERROR(settings_set_value("weather.location", label), TAG, "location");
    ESP_LOGI(TAG, "selected %s (%.4f, %.4f)", label, p->lat, p->lon);
    return ESP_OK;
}

/* Use the stored coordinates if they belong to the current location name. */
static bool coords_from_settings(const settings_t *cfg, double *lat, double *lon)
{
    char *end;
    const char *c = cfg->weather_coords;
    *lat = strtod(c, &end);
    if (end == c || *end != ',') {
        return false;
    }
    c = end + 1;
    *lon = strtod(c, &end);
    if (end == c || *end != ',') {
        return false;
    }
    return strcmp(end + 1, cfg->weather_location) == 0;
}

/* Set s_lat/s_lon/s_place for the configured location. */
static esp_err_t resolve_location(const settings_t *cfg)
{
    double lat, lon;
    if (coords_from_settings(cfg, &lat, &lon)) {
        s_lat = lat;
        s_lon = lon;
        strlcpy(s_place, cfg->weather_location, sizeof(s_place));
        s_geo_for[0] = '\0';
        return ESP_OK;
    }

    char cc[3], key[sizeof(s_geo_for)];
    country_filter(cfg, cc);
    snprintf(key, sizeof(key), "%s|%s", cfg->weather_location, cc);
    if (strcmp(key, s_geo_for) == 0) {
        return ESP_OK;                  /* already resolved */
    }
    weather_place_t p;
    size_t found;
    ESP_RETURN_ON_ERROR(geo_query(cfg->weather_location, cc, 1, &p, &found), TAG, "geocoding");
    if (found == 0) {
        ESP_LOGW(TAG, "location '%s' not found", cfg->weather_location);
        return ESP_ERR_NOT_FOUND;
    }
    s_lat = p.lat;
    s_lon = p.lon;
    char full[96];
    snprintf(full, sizeof(full), "%s%s%s", p.name, p.country[0] ? ", " : "", p.country);
    utf8_trim(full, sizeof(s_place) - 1);
    strlcpy(s_place, full, sizeof(s_place));
    strlcpy(s_geo_for, key, sizeof(s_geo_for));
    ESP_LOGI(TAG, "'%s' -> %s (%.4f, %.4f)", cfg->weather_location, s_place, s_lat, s_lon);
    return ESP_OK;
}

/* -------------------------------------------------------------- Forecast --- */

static esp_err_t fetch_forecast(const settings_t *cfg)
{
    const bool imperial = cfg->weather_units == UNITS_IMPERIAL;
    char url[512];
    snprintf(url, sizeof(url),
             "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
             "&current=temperature_2m,apparent_temperature,weather_code,wind_speed_10m,is_day"
             "&daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max"
             "&forecast_days=%d&timezone=auto&temperature_unit=%s&wind_speed_unit=%s",
             s_lat, s_lon, WEATHER_DAYS, imperial ? "fahrenheit" : "celsius", imperial ? "mph" : "ms");

    web_response_t resp;
    ESP_RETURN_ON_ERROR(web_get(url, &resp), TAG, "forecast request failed");
    esp_err_t err = ESP_FAIL;
    cJSON *root = resp.status == 200 ? cJSON_Parse(resp.body) : NULL;
    const cJSON *cur = root ? cJSON_GetObjectItemCaseSensitive(root, "current") : NULL;
    const cJSON *daily = root ? cJSON_GetObjectItemCaseSensitive(root, "daily") : NULL;
    if (cur && daily) {
        weather_data_t d = { 0 };
        d.updated = time(NULL);
        strlcpy(d.place, s_place, sizeof(d.place));
        d.imperial = imperial;
        d.temp = (float)jnum(cur, "temperature_2m", 0);
        d.feels_like = (float)jnum(cur, "apparent_temperature", d.temp);
        d.wind = (float)jnum(cur, "wind_speed_10m", 0);
        d.code = (int)jnum(cur, "weather_code", -1);
        d.is_day = jnum(cur, "is_day", 1) != 0;

        const cJSON *dates = cJSON_GetObjectItemCaseSensitive(daily, "time");
        const cJSON *codes = cJSON_GetObjectItemCaseSensitive(daily, "weather_code");
        const cJSON *tmax = cJSON_GetObjectItemCaseSensitive(daily, "temperature_2m_max");
        const cJSON *tmin = cJSON_GetObjectItemCaseSensitive(daily, "temperature_2m_min");
        const cJSON *pop = cJSON_GetObjectItemCaseSensitive(daily, "precipitation_probability_max");
        for (int i = 0; i < WEATHER_DAYS && i < cJSON_GetArraySize(dates); i++) {
            const cJSON *dt = cJSON_GetArrayItem(dates, i);
            if (cJSON_IsString(dt)) {
                strlcpy(d.day[i].date, dt->valuestring, sizeof(d.day[i].date));
            }
            const cJSON *v;
            d.day[i].code = (v = cJSON_GetArrayItem(codes, i)) && cJSON_IsNumber(v) ? v->valueint : -1;
            d.day[i].tmax = (v = cJSON_GetArrayItem(tmax, i)) && cJSON_IsNumber(v) ? (float)v->valuedouble : 0;
            d.day[i].tmin = (v = cJSON_GetArrayItem(tmin, i)) && cJSON_IsNumber(v) ? (float)v->valuedouble : 0;
            d.day[i].precip_pct = (v = cJSON_GetArrayItem(pop, i)) && cJSON_IsNumber(v) ? v->valueint : -1;
        }
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_data = d;
        s_have_data = true;
        xSemaphoreGive(s_lock);
        ESP_LOGI(TAG, "%s: %.1f, %s, wind %.1f", d.place, d.temp, weather_code_text(d.code), d.wind);
        err = ESP_OK;
    } else {
        ESP_LOGW(TAG, "forecast failed (HTTP %d)", resp.status);
    }
    cJSON_Delete(root);
    web_response_free(&resp);
    return err;
}

static esp_err_t update(void)
{
    settings_t cfg;
    settings_get(&cfg);
    ESP_RETURN_ON_ERROR(resolve_location(&cfg), TAG, "location");
    return fetch_forecast(&cfg);
}

/* ------------------------------------------------------------------ Task --- */

static void weather_task(void *arg)
{
    uint32_t retry_s = RETRY_MIN_S;
    for (;;) {
        net_wait_ready(UINT32_MAX);
        uint32_t wait_s;
        if (update() == ESP_OK) {
            esp_event_post(DESK_DATA_EVENT, DESK_DATA_WEATHER, NULL, 0, 0);
            settings_t cfg;
            settings_get(&cfg);
            wait_s = (uint32_t)cfg.weather_refresh_min * 60;
            retry_s = RETRY_MIN_S;
        } else {
            wait_s = retry_s;
            retry_s = retry_s * 2 > RETRY_MAX_S ? RETRY_MAX_S : retry_s * 2;
            ESP_LOGW(TAG, "update failed, retrying in %u s", (unsigned)wait_s);
        }
        /* A refresh request or a changed setting wakes the task early. */
        if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(wait_s * 1000)) > 0) {
            /* Woken by a request: several settings often change together, so let them settle. */
            vTaskDelay(pdMS_TO_TICKS(400));
            ulTaskNotifyTake(pdTRUE, 0);
        }
    }
}

void weather_refresh(void)
{
    if (s_task) {
        xTaskNotifyGive(s_task);
    }
}

static void on_setting(const char *key, void *ctx)
{
    weather_refresh();
}

bool weather_get(weather_data_t *out)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const bool have = s_have_data;
    if (have) {
        *out = s_data;
    }
    xSemaphoreGive(s_lock);
    return have;
}

esp_err_t weather_init(void)
{
    s_lock = xSemaphoreCreateMutex();
    ESP_RETURN_ON_FALSE(s_lock, ESP_ERR_NO_MEM, TAG, "mutex");
    ESP_RETURN_ON_ERROR(settings_add_listener("weather.", on_setting, NULL), TAG, "listener");
    ESP_RETURN_ON_FALSE(xTaskCreate(weather_task, "weather", 10240, NULL, 3, &s_task) == pdPASS, ESP_ERR_NO_MEM, TAG,
                        "task");
    return ESP_OK;
}
