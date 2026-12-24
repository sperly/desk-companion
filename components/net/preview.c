/* The Wi-Fi sheet with a network picked, for the simulator's screenshots (built only by
 * tools/simulator). */

#include "ui_widget.h"

void net_wifi_sheet_preview(void);

static void preview(const char *name, ui_preview_step_t step)
{
    (void)name;
    if (step == UI_PREVIEW_SHEET) {
        net_wifi_sheet_preview();
    }
}
UI_PREVIEW_REGISTER("wifi", preview)
