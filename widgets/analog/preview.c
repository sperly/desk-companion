/* For the simulator's screenshots: a different dial style in each theme (built only by tools/simulator). */

#include <stdio.h>

#include "settings.h"
#include "ui.h"
#include "ui_widget.h"

static void preview(const char *widget, ui_preview_step_t step)
{
    static const char *const styles[] = { "classic", "roman", "station", "minimal", "dots" };
    if (step == UI_PREVIEW_DATA) {
        settings_set_value("analog.style", styles[ui_get_theme() % 5]);
    }
}
UI_PREVIEW_REGISTER("analog", preview)
