/* For the simulator's screenshots: a sum in progress (built only by tools/simulator). */

#include "ui_widget.h"

void calc_preview(const char *const *keys, int n);

static void preview(const char *widget, ui_preview_step_t step)
{
    static const char *const keys[] = { "1", "2", "4", "8", "\xC3\x97", "1", "2", "=" , "\xC3\xB7", "8" };
    if (step == UI_PREVIEW_DATA) {
        calc_preview(keys, 10);
    }
}
UI_PREVIEW_REGISTER("calc", preview)
