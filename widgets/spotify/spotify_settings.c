/* Spotify settings (spotify.*) and the Settings card and sheet built from them. */

#include <stdio.h>
#include <string.h>

#include "settings.h"
#include "spotify.h"
#include "ui_widget.h"

static spotify_cfg_t s_cfg;

/* NVS keys are the ones used before settings moved here, so stored values survive. */
static const setting_def_t s_defs[] = {
    { .key = "spotify.client_id", .label = "Client ID (from developer.spotify.com)", .hint = "32 letters and digits",
      .help = "Spotify app Client ID (empty = Spotify off)", .type = SETTING_STR, .flags = SETTING_REQUIRED,
      .max = SPOTIFY_ID_MAX - 1, .nvs_key = "spotify_client", SETTING_FIELD(spotify_cfg_t, client_id) },
    { .key = "spotify.refresh_token", .label = "Refresh token", .flags = SETTING_SECRET | SETTING_HIDDEN,
      .help = "Spotify refresh token from tools/spotify_login.py", .type = SETTING_STR,
      .max = SPOTIFY_TOKEN_MAX - 1, .nvs_key = "spotify_token", SETTING_FIELD(spotify_cfg_t, refresh_token) },
    { .key = "spotify.poll_s", .label = "Update every", .unit = " s", .help = "Now playing poll interval in seconds",
      .type = SETTING_INT, .min = 1, .max = 599, .def_int = 5, .nvs_key = "spotify_poll",
      SETTING_FIELD(spotify_cfg_t, poll_s) },
};

static const settings_group_t s_group = SETTINGS_GROUP("spotify", "Spotify", s_cfg, s_defs);
SETTINGS_REGISTER(s_group)

void spotify_settings(spotify_cfg_t *out)
{
    settings_read(&s_group, out);
}

/* ------------------------------------------------------------ Settings page --- */

static bool summary(char *value, size_t n)
{
    const bool id = settings_is_set("spotify.client_id");
    const bool token = settings_is_set("spotify.refresh_token");
    snprintf(value, n, "%s", id && token ? "Signed in" : id ? "Not signed in" : "Not set up");
    return id;
}

static void info(char *out, size_t n)
{
    snprintf(out, n, "%s", settings_is_set("spotify.refresh_token") ? "Signed in (refresh token saved)"
                                                                     : "Not signed in");
}

static const char *saved(void)
{
    return settings_is_set("spotify.refresh_token") ? "Saved." : "Saved. Now sign in with Import.";
}

static const char *const s_clear[] = { "spotify.refresh_token", NULL };

const ui_settings_page_t spotify_settings_page = {
    .group = "spotify",
    .title = "SPOTIFY",
    .info_label = "Sign-in",
    .info = info,
    .help = "Run tools/spotify_login.py --sd on a computer and copy the DESK.CFG it writes to the uSD card. "
            "Then tap Import from SD card.",
    .summary = summary,
    .status = spotify_status_text,
    .saved = saved,
    .sd_import = true,
    .clear_label = "Sign out",
    .clear_keys = s_clear,
    .cleared = "Signed out of Spotify.",
};
