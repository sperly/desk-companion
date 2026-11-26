/* Mock weather for the simulator's screenshots (built only by tools/simulator). */

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "settings.h"
#include "ui_widget.h"
#include "weather.h"

static void preview(const char *widget, ui_preview_step_t step)
{
    if (step != UI_PREVIEW_DATA) {
        return;
    }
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
