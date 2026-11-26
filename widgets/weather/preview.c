/* Mock weather for the simulator's screenshots (built only by tools/simulator). */

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "settings.h"
#include "ui_widget.h"
#include "weather.h"

void weather_sheet_preview(const char *query, const weather_place_t *places, size_t count);

static void preview(const char *widget, ui_preview_step_t step)
{
    if (step == UI_PREVIEW_SHEET) {
        weather_place_t p[3];
        memset(p, 0, sizeof(p));
        snprintf(p[0].name, sizeof(p[0].name), "G\xc3\xb6teborg");
        snprintf(p[0].region, sizeof(p[0].region), "V\xc3\xa4stra G\xc3\xb6taland");
        snprintf(p[0].country, sizeof(p[0].country), "Sweden");
        snprintf(p[1].name, sizeof(p[1].name), "Gothenburg");
        snprintf(p[1].region, sizeof(p[1].region), "Nebraska");
        snprintf(p[1].country, sizeof(p[1].country), "United States");
        snprintf(p[2].name, sizeof(p[2].name), "G\xc3\xb6ttingen");
        snprintf(p[2].region, sizeof(p[2].region), "Lower Saxony");
        snprintf(p[2].country, sizeof(p[2].country), "Germany");
        weather_sheet_preview("G\xc3\xb6teborg", p, 3);
        return;
    }

    settings_set_value("weather.location", "Stockholm, Sweden");
    weather_data_t w = { 0 };
    w.updated = time(NULL) - 120;
    strcpy(w.place, "Stockholm, Sweden");
    w.temp = -0.4f; w.feels_like = -4.0f; w.wind = 2.1f; w.code = 3; w.is_day = true;
    const struct { const char *d; int code; float hi, lo; int pop; } days[WEATHER_DAYS] = {
        { "2026-11-26", 3, 0.4f, -4.2f, 0 },
        { "2026-11-27", 2, 0.8f, -3.3f, 10 },
        { "2026-11-28", 61, 2.2f, -0.6f, 70 },
        { "2026-11-29", 71, 3.3f, 0.2f, 40 },
    };
    for (int i = 0; i < WEATHER_DAYS; i++) {
        strcpy(w.day[i].date, days[i].d);
        w.day[i].code = days[i].code; w.day[i].tmax = days[i].hi; w.day[i].tmin = days[i].lo;
        w.day[i].precip_pct = days[i].pop;
    }
    ui_publish("weather", &w);
}
UI_PREVIEW_REGISTER("weather", preview)
