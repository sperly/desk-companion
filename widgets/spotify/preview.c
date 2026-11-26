/* Mock playback for the simulator's screenshots (built only by tools/simulator). */

#include <string.h>
#include <time.h>

#include "settings.h"
#include "spotify.h"
#include "ui_widget.h"

static void preview(const char *widget, ui_preview_step_t step)
{
    if (step != UI_PREVIEW_DATA) {
        return;
    }
    /* Made-up values; the screenshots keep settings in memory only. */
    settings_set_value("spotify.client_id", "3f9c0a7e5b1d4c6e8a2b7d9f0e1c3a5b");
    settings_set_value("spotify.refresh_token", "preview-token");

    static spotify_data_t d;
    memset(&d, 0, sizeof(d));
    d.configured = true;
    d.connected = true;
    d.has_track = true;
    d.playing = true;
    strcpy(d.now.title, "Dancing On My Own");
    strcpy(d.now.artists, "Robyn");
    strcpy(d.now.album, "Body Talk");
    d.position_s = 83;
    d.length_s = 288;
    d.updated = time(NULL);
    const char *qt[4] = { "Ghost", "Call Your Girlfriend", "Hang With Me", "Indestructible" };
    d.queue_n = 4;
    for (int i = 0; i < 4; i++) {
        strcpy(d.queue[i].title, qt[i]);
        strcpy(d.queue[i].artists, "Robyn");
    }
    spotify_preview_set(&d);
}
UI_PREVIEW_REGISTER("spotify", preview)
