/* Core settings (display.*, ui.*), shared by the firmware and the PC simulator. */

#include "core_settings.h"

#include "sdkconfig.h"
#include "settings.h"
#include "ui.h"

#define THEMES_MAX 16

static core_cfg_t s_cfg;
static const char *s_theme_names[THEMES_MAX];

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
