/* A fixed time for the simulator's screenshots (built only by tools/simulator). */

#include <time.h>

#include "ui_widget.h"

static void preview(const char *widget, ui_preview_step_t step)
{
    if (step != UI_PREVIEW_DATA) {
        return;
    }
    struct tm tm = { 0 };
    tm.tm_year = 2026 - 1900; tm.tm_mon = 10; tm.tm_mday = 26; tm.tm_hour = 14; tm.tm_min = 32;
    tm.tm_wday = 4; tm.tm_yday = 329;
    ui_publish("time", &tm);
}
UI_PREVIEW_REGISTER("clock", preview)
