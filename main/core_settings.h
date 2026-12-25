#pragma once

/* Settings of the core: display brightness and schedule, UI theme, background images, Aurora's
 * colours and dashboard layout. */

#include <stdbool.h>
#include <stdint.h>

#define CORE_LAYOUT_MAX 200
#define CORE_BG_MAX     400
#define CORE_DAY_MIN    1440            /* minutes in a day; 24:00 is the same as 00:00 */

typedef struct {
    uint8_t brightness;                 /* display.brightness, 0-100 % */
    uint8_t theme;                      /* ui.theme, index into the UI's theme table */
    char    layout[CORE_LAYOUT_MAX];    /* ui.layout, "clock,weather/news"; "" = default */
    char    backgrounds[CORE_BG_MAX];   /* ui.backgrounds, "Midnight=lake.jpg;Aurora=sky.jpg" */
    /* Aurora's colours, "#RRGGBB" ("" = as designed), and glass in % (ui.aurora.*) */
    char    aurora_bg[8], aurora_bg2[8], aurora_card[8], aurora_text[8], aurora_accent[8], aurora_accent2[8];
    uint8_t aurora_glass;
    /* The screen stays lit from on_from until on_until, minutes after midnight (display.on_*).
     * The same time for both: lit all the time. */
    uint16_t on_from, on_until;
} core_cfg_t;

/** Copy of the core settings. */
void core_settings(core_cfg_t *out);

/** The schedule keeps the screen lit all day (on_from and on_until are the same time). */
bool core_schedule_always(const core_cfg_t *c);

/** The schedule keeps the screen lit at `minute` after midnight (0-1439). */
bool core_schedule_on(const core_cfg_t *c, int minute);
