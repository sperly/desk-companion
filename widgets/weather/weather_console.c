/* Serial console command "weather": show, refresh, search and pick a place. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "esp_console.h"
#include "settings.h"
#include "weather.h"

static weather_place_t s_found[WEATHER_SEARCH_MAX];
static size_t s_found_n;

static int search_cmd(int argc, char **argv)
{
    /* "weather search Göteborg" or "weather search \"Ale kommun\"": join all words */
    char query[WEATHER_LOCATION_MAX] = "";
    for (int i = 2; i < argc; i++) {
        if (i > 2) strlcat(query, " ", sizeof(query));
        strlcat(query, argv[i], sizeof(query));
    }
    s_found_n = 0;
    esp_err_t err = weather_search(query, s_found, WEATHER_SEARCH_MAX, &s_found_n);
    if (err == ESP_ERR_INVALID_ARG) {
        printf("usage: weather search <at least 2 letters>\n");
        return 1;
    }
    if (err != ESP_OK) {
        printf("search failed: %s (network ready? 'status')\n", esp_err_to_name(err));
        return 1;
    }
    weather_cfg_t cfg;
    weather_settings(&cfg);
    if (s_found_n == 0) {
        printf("no places match '%s'%s%s\n", query, cfg.country[0] ? " in country " : "", cfg.country);
        printf("(country filter: weather.country; 'set weather.country \"\"' searches worldwide)\n");
        return 0;
    }
    for (size_t i = 0; i < s_found_n; i++) {
        const weather_place_t *p = &s_found[i];
        char label[64];
        weather_place_label(p, label, sizeof(label));
        printf("%2u  %-40s %8.4f %8.4f", (unsigned)i + 1, label, p->lat, p->lon);
        if (p->population) printf("  pop %u", (unsigned)p->population);
        printf("\n");
    }
    printf("use 'weather pick <number>'\n");
    return 0;
}

static int cmd_weather(int argc, char **argv)
{
    if (argc >= 2 && strcmp(argv[1], "search") == 0) {
        return search_cmd(argc, argv);
    }
    if (argc >= 2 && strcmp(argv[1], "pick") == 0) {
        const int n = argc == 3 ? atoi(argv[2]) : 0;
        if (n < 1 || (size_t)n > s_found_n) {
            printf("usage: weather pick <number from the last 'weather search'>\n");
            return 1;
        }
        if (weather_select(&s_found[n - 1]) != ESP_OK) {
            printf("failed\n");
            return 1;
        }
        char v[WEATHER_LOCATION_MAX];
        settings_get_value("weather.location", v, sizeof(v), false);
        printf("weather.location = %s\nfetching... run 'weather' in a few seconds\n", v);
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "refresh") == 0) {
        weather_refresh();
        printf("refreshing... run 'weather' again in a few seconds\n");
        return 0;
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
        .help = "Show weather; refresh | search <text> | pick <n>",
        .hint = "[refresh|search <text>|pick <n>]",
        .func = cmd_weather,
    };
    esp_console_cmd_register(&cmd);
}
