/*
 * Location service: the location.* settings and the place lookup (Open-Meteo geocoding,
 * no API key).
 */

#include "location.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "cJSON.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "net.h"
#include "settings.h"
#include "web.h"

static const char *TAG = "location";

#define RETRY_MIN_S 30
#define RETRY_MAX_S 600

/* ================================================================ Settings == */

typedef struct {
    char name[LOCATION_NAME_MAX];
    char country[3];
    char coords[LOCATION_COORDS_MAX];
} location_cfg_t;

static location_cfg_t s_cfg;

/* The keys were weather.* when the place belonged to the weather widget. The NVS keys
 * are unchanged and the old keys still work as aliases, so nothing needs migrating. */
static const setting_def_t s_defs[] = {
    { .key = "location.name", .alias = "weather.location", .label = "Place",
      .help = "City or town, e.g. Stockholm", .type = SETTING_STR, .min = 1, .max = LOCATION_NAME_MAX - 1,
      .def_str = "Stockholm", .nvs_key = "wx_loc", SETTING_FIELD(location_cfg_t, name) },
    { .key = "location.country", .alias = "weather.country", .label = "Country",
      .help = "Country filter for the place search, 2-letter code e.g. SE (empty = worldwide)",
      .type = SETTING_STR, .max = 2, .def_str = "SE", .nvs_key = "wx_country",
      SETTING_FIELD(location_cfg_t, country) },
    { .key = "location.coords", .alias = "weather.coords", .label = "Position", .flags = SETTING_HIDDEN,
      .help = "Position of the place, \"lat,lon,name\" (set by a search pick or a lookup)", .type = SETTING_STR,
      .max = LOCATION_COORDS_MAX - 1, .nvs_key = "wx_coords", SETTING_FIELD(location_cfg_t, coords) },
};

static const settings_group_t s_group = SETTINGS_GROUP("location", "Location", s_cfg, s_defs);
SETTINGS_REGISTER(s_group)

static void read_cfg(location_cfg_t *out)
{
    settings_read(&s_group, out);
}

/* ================================================================== Helpers == */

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

/* Cut a UTF-8 string to at most max bytes without splitting a character. */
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

/* location.country as "SE", or "" if it is not two letters. */
static void country_filter(const location_cfg_t *cfg, char out[3])
{
    out[0] = out[1] = out[2] = '\0';
    if (isalpha((unsigned char)cfg->country[0]) && isalpha((unsigned char)cfg->country[1])) {
        out[0] = (char)toupper((unsigned char)cfg->country[0]);
        out[1] = (char)toupper((unsigned char)cfg->country[1]);
    }
}

/* "lat,lon,name": true when it parses and belongs to `name`. */
static bool parse_coords(const location_cfg_t *cfg, double *lat, double *lon)
{
    char *end;
    const char *c = cfg->coords;
    *lat = strtod(c, &end);
    if (end == c || *end != ',') {
        return false;
    }
    c = end + 1;
    *lon = strtod(c, &end);
    if (end == c || *end != ',') {
        return false;
    }
    return strcmp(end + 1, cfg->name) == 0 && *lat >= -90 && *lat <= 90 && *lon >= -180 && *lon <= 180;
}

/* ================================================================ Geocoding == */

static esp_err_t geo_query(const char *name, const char *country, int count, location_place_t *out, size_t *found)
{
    char enc[3 * LOCATION_NAME_MAX];
    web_url_encode(name, enc, sizeof(enc));
    char url[320];
    int n = snprintf(url, sizeof(url),
                     "https://geocoding-api.open-meteo.com/v1/search?name=%s&count=%d&language=en&format=json", enc,
                     count);
    if (country[0]) {
        snprintf(url + n, sizeof(url) - n, "&countryCode=%s", country);
    }

    *found = 0;
    web_response_t resp;
    ESP_RETURN_ON_ERROR(web_get(url, &resp), TAG, "geocoding request failed");
    esp_err_t err = ESP_FAIL;
    cJSON *root = resp.status == 200 ? cJSON_Parse(resp.body) : NULL;
    if (root) {
        /* No match: the API leaves out "results". */
        const cJSON *results = cJSON_GetObjectItemCaseSensitive(root, "results");
        const cJSON *r;
        cJSON_ArrayForEach(r, results) {
            if (*found >= (size_t)count) {
                break;
            }
            location_place_t *p = &out[*found];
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

void location_place_label(const location_place_t *p, char *out, size_t out_size)
{
    location_cfg_t cfg;
    read_cfg(&cfg);
    char cc[3];
    country_filter(&cfg, cc);

    size_t n = (size_t)snprintf(out, out_size, "%s", p->name);
    if (p->region[0] && strcmp(p->region, p->name) != 0 && n < out_size) {
        n += (size_t)snprintf(out + n, out_size - n, ", %s", p->region);
    }
    if (strcasecmp(cc, p->cc) != 0 && p->country[0] && n < out_size) {
        snprintf(out + n, out_size - n, ", %s", p->country);
    }
    utf8_trim(out, out_size < LOCATION_NAME_MAX ? out_size - 1 : LOCATION_NAME_MAX - 1);
}

esp_err_t location_search(const char *query, location_place_t *out, size_t max, size_t *found)
{
    ESP_RETURN_ON_FALSE(query && out && found && max > 0, ESP_ERR_INVALID_ARG, TAG, "bad argument");
    while (*query == ' ') query++;
    char q[LOCATION_NAME_MAX];
    strlcpy(q, query, sizeof(q));
    for (size_t l = strlen(q); l > 0 && q[l - 1] == ' '; l--) q[l - 1] = '\0';
    ESP_RETURN_ON_FALSE(strlen(q) >= 2, ESP_ERR_INVALID_ARG, TAG, "query too short");
    ESP_RETURN_ON_ERROR(net_wait_ready(5000), TAG, "network not ready");

    location_cfg_t cfg;
    read_cfg(&cfg);
    char cc[3];
    country_filter(&cfg, cc);
    return geo_query(q, cc, max < LOCATION_SEARCH_MAX ? (int)max : LOCATION_SEARCH_MAX, out, found);
}

esp_err_t location_select(const location_place_t *p)
{
    ESP_RETURN_ON_FALSE(p, ESP_ERR_INVALID_ARG, TAG, "no place");
    char label[LOCATION_NAME_MAX];
    location_place_label(p, label, sizeof(label));
    char coords[LOCATION_COORDS_MAX];
    snprintf(coords, sizeof(coords), "%.4f,%.4f,%s", p->lat, p->lon, label);
    /* Coordinates first: they only count once the name matches them. */
    ESP_RETURN_ON_ERROR(settings_set_value("location.coords", coords), TAG, "coords");
    ESP_RETURN_ON_ERROR(settings_set_value("location.name", label), TAG, "name");
    ESP_LOGI(TAG, "selected %s (%.4f, %.4f)", label, p->lat, p->lon);
    return ESP_OK;
}

/* ================================================================== Service == */

static SemaphoreHandle_t s_resolve_lock;
static TaskHandle_t s_task;

bool location_get(location_t *out)
{
    location_cfg_t cfg;
    read_cfg(&cfg);
    memset(out, 0, sizeof(*out));
    strlcpy(out->name, cfg.name, sizeof(out->name));
    out->valid = cfg.name[0] && parse_coords(&cfg, &out->lat, &out->lon);
    return out->valid;
}

esp_err_t location_resolve(void)
{
    location_t loc;
    if (location_get(&loc)) {
        return ESP_OK;
    }
    if (!loc.name[0]) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_resolve_lock) {
        xSemaphoreTake(s_resolve_lock, portMAX_DELAY);
    }
    esp_err_t err = ESP_OK;
    if (!location_get(&loc)) {          /* another task may have just done it */
        location_cfg_t cfg;
        read_cfg(&cfg);
        char cc[3];
        country_filter(&cfg, cc);
        location_place_t p;
        size_t found = 0;
        err = geo_query(cfg.name, cc, 1, &p, &found);
        if (err == ESP_OK && found == 0) {
            ESP_LOGW(TAG, "no place is called '%s'", cfg.name);
            err = ESP_ERR_NOT_FOUND;
        }
        if (err == ESP_OK) {
            char coords[LOCATION_COORDS_MAX];
            snprintf(coords, sizeof(coords), "%.4f,%.4f,%s", p.lat, p.lon, cfg.name);
            err = settings_set_value("location.coords", coords);
            ESP_LOGI(TAG, "'%s' is at %.4f, %.4f (%s)", cfg.name, p.lat, p.lon, p.country);
        }
    }
    if (s_resolve_lock) {
        xSemaphoreGive(s_resolve_lock);
    }
    return err;
}

static void location_task(void *arg)
{
    uint32_t retry_s = RETRY_MIN_S;
    for (;;) {
        location_t loc;
        uint32_t wait_s = 0;            /* 0 = until a setting changes */
        if (!location_get(&loc) && loc.name[0]) {
            net_wait_ready(UINT32_MAX);
            const esp_err_t err = location_resolve();
            if (err != ESP_OK && err != ESP_ERR_NOT_FOUND) {
                wait_s = retry_s;       /* network trouble: try again later */
                retry_s = retry_s * 2 > RETRY_MAX_S ? RETRY_MAX_S : retry_s * 2;
            } else {
                retry_s = RETRY_MIN_S;
            }
        }
        if (ulTaskNotifyTake(pdTRUE, wait_s ? pdMS_TO_TICKS(wait_s * 1000) : portMAX_DELAY) > 0) {
            vTaskDelay(pdMS_TO_TICKS(400));     /* name and coords often change together */
            ulTaskNotifyTake(pdTRUE, 0);
        }
    }
}

static void on_setting(const char *key, void *ctx)
{
    (void)ctx;
    if (s_task && strcmp(key, "location.coords") != 0) {
        xTaskNotifyGive(s_task);
    }
}

esp_err_t location_start(void)
{
    if (s_task) {
        return ESP_OK;
    }
    s_resolve_lock = xSemaphoreCreateMutex();
    ESP_RETURN_ON_FALSE(s_resolve_lock, ESP_ERR_NO_MEM, TAG, "mutex");
    ESP_RETURN_ON_ERROR(settings_add_listener("location.", on_setting, NULL), TAG, "listener");
    ESP_RETURN_ON_FALSE(xTaskCreate(location_task, "location", 8192, NULL, 3, &s_task) == pdPASS, ESP_ERR_NO_MEM,
                        TAG, "task");
    return ESP_OK;
}
