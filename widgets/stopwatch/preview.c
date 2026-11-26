/* For the simulator's screenshots: a stopped watch with three laps (built only by tools/simulator). */

#include <stdint.h>

#include "ui_widget.h"

void stopwatch_preview(uint32_t elapsed_ms, const uint32_t *lap_end, int laps);

static void preview(const char *widget, ui_preview_step_t step)
{
    static const uint32_t laps[] = { 61240, 119870, 183050 };
    if (step == UI_PREVIEW_DATA) {
        stopwatch_preview(204310, laps, 3);
    }
}
UI_PREVIEW_REGISTER("stopwatch", preview)
