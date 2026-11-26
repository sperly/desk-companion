/* Mock search results for the simulator's screenshots (built only by tools/simulator). */

#include <stdio.h>
#include <string.h>

#include "location.h"
#include "settings.h"
#include "ui_widget.h"

void location_sheet_preview(const char *query, const location_place_t *places, size_t count);

static void preview(const char *name, ui_preview_step_t step)
{
    if (step == UI_PREVIEW_DATA) {
        settings_set_value("location.coords", "59.3294,18.0687,Stockholm");
        settings_set_value("location.name", "Stockholm");
        return;
    }
    location_place_t p[3];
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
    location_sheet_preview("G\xc3\xb6teborg", p, 3);
}
UI_PREVIEW_REGISTER("location", preview)
