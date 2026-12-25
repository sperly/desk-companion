/* Core settings (display.*, ui.*), shared by the firmware and the PC simulator. */

#include "core_settings.h"

#include "sdkconfig.h"
#include "settings.h"
#include "ui.h"

#define THEMES_MAX 16

static core_cfg_t s_cfg;
static const char *s_theme_names[THEMES_MAX];

#define AURORA_COLOR(key_, label_, nvs_, field_)                                                      \
    { .key = key_, .label = label_, .flags = SETTING_HIDDEN, .type = SETTING_STR, .max = 7, .nvs_key = nvs_, \
      .help = label_ " colour, #RRGGBB (empty = as designed)", SETTING_FIELD(core_cfg_t, field_) }

/* Not const: the theme range and names come from the UI's theme table at start-up. */
static setting_def_t s_defs[] = {
    { .key = "display.brightness", .label = "Brightness", .help = "Backlight level in percent", .unit = " %",
      .type = SETTING_INT, .max = 100, .step = 10, .def_int = CONFIG_DESK_DEFAULT_BRIGHTNESS, .nvs_key = "bright",
      SETTING_FIELD(core_cfg_t, brightness) },
    { .key = "ui.theme", .label = "Theme", .help = "Look of the whole interface", .type = SETTING_ENUM,
      .enum_names = s_theme_names, .nvs_key = "ui_theme", SETTING_FIELD(core_cfg_t, theme) },
    { .key = "ui.layout", .label = "Layout", .flags = SETTING_HIDDEN,
      .help = "Dashboard widgets left to right, pages split by '/', e.g. clock,weather,mail/spotify,news "
              "(empty = default)",
      .type = SETTING_STR, .max = CORE_LAYOUT_MAX - 1, .nvs_key = "ui_layout", SETTING_FIELD(core_cfg_t, layout) },
    { .key = "ui.backgrounds", .label = "Backgrounds", .flags = SETTING_HIDDEN,
      .help = "Background image per theme, files in /sdcard/backgrounds: Theme=file;Theme=file, "
              "e.g. Midnight=lake.jpg;Aurora=sky.jpg (empty = none)",
      .type = SETTING_STR, .max = CORE_BG_MAX - 1, .nvs_key = "ui_bgs", SETTING_FIELD(core_cfg_t, backgrounds) },
    /* Aurora's own look, set in Settings > Theme > Aurora. */
    AURORA_COLOR("ui.aurora.bg", "Aurora background left", "ui_aur_bg", aurora_bg),
    AURORA_COLOR("ui.aurora.bg2", "Aurora background right", "ui_aur_bg2", aurora_bg2),
    AURORA_COLOR("ui.aurora.card", "Aurora widgets", "ui_aur_card", aurora_card),
    AURORA_COLOR("ui.aurora.text", "Aurora text", "ui_aur_text", aurora_text),
    AURORA_COLOR("ui.aurora.accent", "Aurora highlight 1", "ui_aur_acc", aurora_accent),
    AURORA_COLOR("ui.aurora.accent2", "Aurora highlight 2", "ui_aur_acc2", aurora_accent2),
    { .key = "ui.aurora.glass", .label = "Aurora glass", .flags = SETTING_HIDDEN, .unit = " %",
      .help = "How see-through Aurora's cards are, 0 = solid, 100 = invisible",
      .type = SETTING_INT, .max = 100, .step = 5, .def_int = 80, .nvs_key = "ui_aur_glass",
      SETTING_FIELD(core_cfg_t, aurora_glass) },
    /* When the screen stays lit (Settings > Schedule); outside those hours a touch lights it. */
    { .key = "display.on_from", .label = "Screen on from", .flags = SETTING_HIDDEN, .unit = " min",
      .help = "Minutes after midnight the screen stays lit from, e.g. 420 = 07:00 "
              "(the same as display.on_until = lit all the time)",
      .type = SETTING_INT, .max = CORE_DAY_MIN, .step = 15, .def_int = 0, .nvs_key = "on_from",
      SETTING_FIELD(core_cfg_t, on_from) },
    { .key = "display.on_until", .label = "Screen on until", .flags = SETTING_HIDDEN, .unit = " min",
      .help = "Minutes after midnight the screen stays lit until, e.g. 1320 = 22:00; after it a touch "
              "lights it for 2 minutes",
      .type = SETTING_INT, .max = CORE_DAY_MIN, .step = 15, .def_int = 0, .nvs_key = "on_until",
      SETTING_FIELD(core_cfg_t, on_until) },
};

static settings_group_t s_group = SETTINGS_GROUP("core", "Display", s_cfg, s_defs);

static void __attribute__((constructor)) core_settings_register(void)
{
    int n = ui_theme_count();
    n = n < THEMES_MAX ? n : THEMES_MAX;
    for (int i = 0; i < n; i++) {
        s_theme_names[i] = ui_theme_name(i);
    }
    s_defs[1].max = n - 1;
    settings_register(&s_group);
}

void core_settings(core_cfg_t *out)
{
    settings_read(&s_group, out);
}

bool core_schedule_always(const core_cfg_t *c)
{
    return c->on_from % CORE_DAY_MIN == c->on_until % CORE_DAY_MIN;
}

bool core_schedule_on(const core_cfg_t *c, int minute)
{
    const int from = c->on_from % CORE_DAY_MIN, until = c->on_until % CORE_DAY_MIN;
    if (from == until) {
        return true;
    }
    return from < until ? minute >= from && minute < until      /* 07:00-22:00 */
                        : minute >= from || minute < until;     /* 22:00-07:00, over midnight */
}
