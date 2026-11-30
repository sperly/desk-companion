/* Meeting settings (meeting.*) and the Settings card and sheet built from them. */

#include <stdio.h>
#include <string.h>

#include "meeting.h"
#include "settings.h"
#include "ui_widget.h"

static meeting_cfg_t s_cfg;

static const setting_def_t s_defs[] = {
    { .key = "meeting.ble", .label = "Bluetooth", .help = "Let the meeting-indicator service on the PC connect",
      .type = SETTING_BOOL, .max = 1, .def_int = 1, .nvs_key = "meet_ble", SETTING_FIELD(meeting_cfg_t, ble) },
    { .key = "meeting.name", .label = "Bluetooth name", .hint = "meeting-indicator",
      .help = "Name the PC looks for (ble.name in its config.toml)", .type = SETTING_STR, .min = 1,
      .max = MEETING_NAME_MAX - 1, .def_str = "meeting-indicator", .nvs_key = "meet_name",
      SETTING_FIELD(meeting_cfg_t, name) },
};

static const settings_group_t s_group = SETTINGS_GROUP("meeting", "Meeting", s_cfg, s_defs);
SETTINGS_REGISTER(s_group)

void meeting_settings(meeting_cfg_t *out)
{
    settings_read(&s_group, out);
}

/* ------------------------------------------------------------ Settings page --- */

static bool summary(char *value, size_t n)
{
    meeting_cfg_t cfg;
    meeting_settings(&cfg);
    snprintf(value, n, "%s", cfg.ble ? cfg.name : "Bluetooth off");
    return cfg.ble;
}

static void status(char *out, size_t n)
{
    meeting_data_t d;
    meeting_get(&d);
    if (d.link == MEETING_LINK_UNAVAILABLE && d.detail[0]) {
        snprintf(out, n, "Unavailable: %s", d.detail);
    } else {
        snprintf(out, n, "%c%s", meeting_link_name(d.link)[0] - 'a' + 'A', meeting_link_name(d.link) + 1);
    }
}

const ui_settings_page_t meeting_settings_page = {
    .group = "meeting",
    .title = "MEETING",
    .help = "On the PC, set transport = \"ble\" in the meeting-indicator config and the same name as ble.name. "
            "The first connection pairs the display; no code is needed.",
    .summary = summary,
    .status = status,
    .button = "Change",
    .button_new = "Change",
};
