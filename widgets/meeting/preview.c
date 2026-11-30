/* Mock lamp state for the simulator's screenshots (built only by tools/simulator). */

#include "meeting.h"
#include "ui_widget.h"

static void preview(const char *widget, ui_preview_step_t step)
{
    if (step != UI_PREVIEW_DATA) {
        return;
    }
    /* A solid state: the shots must not depend on the flashing phase. */
    const meeting_data_t d = {
        .link = MEETING_LINK_CONNECTED,
        .call = MEETING_CALL_ON,
        .output_muted = false,
        .mic_muted = false,
        .have_state = true,
        .have_next = true,
        .next_in_min = 45,
        .next_start = "14:30",
        .next_title = "Design review",
    };
    meeting_preview_set(&d);
}
UI_PREVIEW_REGISTER("meeting", preview)
