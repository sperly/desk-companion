/*
 * Weather from Open-Meteo (no API key) for the shared location (location.h): current
 * conditions and a daily forecast. Also the serial console command "weather".
 */

#include "weather.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "cJSON.h"
#include "esp_console.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "location.h"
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


/* ----------------------------------------------------------------- JSON --- */

static double jnum(const cJSON *obj, const char *name, double fallback)
{
    const cJSON *n = cJSON_GetObjectItemCaseSensitive(obj, name);
    return cJSON_IsNumber(n) ? n->valuedouble : fallback;
}


/* -------------------------------------------------------------- Forecast --- */

static esp_err_t fetch_forecast(const weather_cfg_t *cfg, const location_t *loc)
{
    const bool imperial = cfg->units == WEATHER_IMPERIAL;
    char url[512];
    snprintf(url, sizeof(url),
             "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
             "&current=temperature_2m,apparent_temperature,weather_code,wind_speed_10m,is_day"
             "&daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max"
             "&forecast_days=%d&timezone=auto&temperature_unit=%s&wind_speed_unit=%s",
             loc->lat, loc->lon, WEATHER_DAYS, imperial ? "fahrenheit" : "celsius", imperial ? "mph" : "ms");

    web_response_t resp;
    ESP_RETURN_ON_ERROR(web_get(url, &resp), TAG, "forecast request failed");
    esp_err_t err = ESP_FAIL;
    cJSON *root = resp.status == 200 ? cJSON_Parse(resp.body) : NULL;
    const cJSON *cur = root ? cJSON_GetObjectItemCaseSensitive(root, "current") : NULL;
    const cJSON *daily = root ? cJSON_GetObjectItemCaseSensitive(root, "daily") : NULL;
    if (cur && daily) {
        weather_data_t d = { 0 };
        d.updated = time(NULL);
        strlcpy(d.place, loc->name, sizeof(d.place));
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
    weather_cfg_t cfg;
    weather_settings(&cfg);
    ESP_RETURN_ON_ERROR(location_resolve(), TAG, "location");
    location_t loc;
    ESP_RETURN_ON_FALSE(location_get(&loc), ESP_ERR_INVALID_STATE, TAG, "no location");
    return fetch_forecast(&cfg, &loc);
}

/* ------------------------------------------------------------------ Task --- */

static void weather_task(void *arg)
{
    uint32_t retry_s = RETRY_MIN_S;
    for (;;) {
        net_wait_ready(UINT32_MAX);
        uint32_t wait_s;
        if (update() == ESP_OK) {
            weather_card_push();
            weather_cfg_t cfg;
            weather_settings(&cfg);
            wait_s = (uint32_t)cfg.refresh_min * 60;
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
    if (!s_lock) {
        return false;                   /* not started (simulator screenshots) */
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const bool have = s_have_data;
    if (have) {
        *out = s_data;
    }
    xSemaphoreGive(s_lock);
    return have;
}

esp_err_t weather_start(void)
{
    s_lock = xSemaphoreCreateMutex();
    ESP_RETURN_ON_FALSE(s_lock, ESP_ERR_NO_MEM, TAG, "mutex");
    ESP_RETURN_ON_ERROR(settings_add_listener("weather.", on_setting, NULL), TAG, "listener");
    ESP_RETURN_ON_ERROR(settings_add_listener("location.", on_setting, NULL), TAG, "listener");
    ESP_RETURN_ON_FALSE(xTaskCreate(weather_task, "weather", 10240, NULL, 3, &s_task) == pdPASS, ESP_ERR_NO_MEM, TAG,
                        "task");
    return ESP_OK;
}

/* ----------------------------------------------------------------- Console --- */

static int cmd_weather(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "refresh") == 0) {
        weather_refresh();
        printf("refreshing... run 'weather' again in a few seconds\n");
        return 0;
    }
    if (argc != 1) {
        printf("usage: weather [refresh]   (the place: 'location')\n");
        return 1;
    }
    weather_data_t w;
    if (!weather_get(&w)) {
        printf("no weather data yet (network ready? 'status'; 'weather refresh')\n");
        return 1;
    }
    const char *tu = w.imperial ? "F" : "C", *wu = w.imperial ? "mph" : "m/s";
    const long age = (long)(time(NULL) - w.updated);
    printf("%s  (updated %ld min %ld s ago)\n", w.place, age / 60, age % 60);
    printf("Now: %.1f %s (feels %.1f), %s, wind %.1f %s, %s\n", w.temp, tu, w.feels_like, weather_code_text(w.code),
           w.wind, wu, w.is_day ? "day" : "night");
    for (int i = 0; i < WEATHER_DAYS; i++) {
        printf("  %s  %5.1f / %5.1f %s  rain %3d%%  %s\n", w.day[i].date, w.day[i].tmin, w.day[i].tmax, tu,
               w.day[i].precip_pct, weather_code_text(w.day[i].code));
    }
    return 0;
}

void weather_console(void)
{
    const esp_console_cmd_t cmd = {
        .command = "weather",
        .help = "Show the weather; refresh fetches it now",
        .hint = "[refresh]",
        .func = cmd_weather,
    };
    esp_console_cmd_register(&cmd);
}
