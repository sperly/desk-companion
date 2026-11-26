/*
 * Weather settings: the weather.* group and its card on the Settings screen. The place
 * is the shared location (Settings > Location).
 */

#include <stdio.h>

#include "settings.h"
#include "ui_widget.h"
#include "weather.h"

/* ================================================================ Settings == */

static weather_cfg_t s_cfg;
static const char *const s_units_names[] = { [WEATHER_METRIC] = "metric", [WEATHER_IMPERIAL] = "imperial" };

/* NVS keys are the ones used before settings moved here, so stored values survive. */
static const setting_def_t s_defs[] = {
    { .key = "weather.units", .label = "Units", .help = "Temperature and wind units", .type = SETTING_ENUM,
      .max = WEATHER_IMPERIAL, .enum_names = s_units_names, .def_int = WEATHER_METRIC, .nvs_key = "wx_units",
      SETTING_FIELD(weather_cfg_t, units) },
    { .key = "weather.refresh_min", .label = "Update every", .unit = " min",
      .help = "Weather refresh interval in minutes", .type = SETTING_INT, .min = 5, .max = 240, .step = 5,
      .def_int = 15, .nvs_key = "wx_refresh", SETTING_FIELD(weather_cfg_t, refresh_min) },
};

static const settings_group_t s_group = SETTINGS_GROUP("weather", "Weather", s_cfg, s_defs);
SETTINGS_REGISTER(s_group)

void weather_settings(weather_cfg_t *out)
{
    settings_read(&s_group, out);
}

/* ============================================================ Settings card == */

static bool page_summary(char *value, size_t n)
{
    weather_cfg_t cfg;
    weather_settings(&cfg);
    snprintf(value, n, "%s, every %u min", cfg.units == WEATHER_IMPERIAL ? "\xc2\xb0" "F" : "\xc2\xb0" "C",
             (unsigned)cfg.refresh_min);
    return true;
}

const ui_settings_page_t weather_settings_page = {
    .group = "weather",
    .title = "WEATHER",
    .help = "The place is set in Settings > Location.",
    .summary = page_summary,
};

