#pragma once

/* Settings of the core: display brightness, UI theme, background images, Aurora's colours and
 * dashboard layout. */

#include <stdint.h>

#define CORE_LAYOUT_MAX 200
#define CORE_BG_MAX     400

typedef struct {
    uint8_t brightness;                 /* display.brightness, 0-100 % */
    uint8_t theme;                      /* ui.theme, index into the UI's theme table */
    char    layout[CORE_LAYOUT_MAX];    /* ui.layout, "clock,weather/news"; "" = default */
    char    backgrounds[CORE_BG_MAX];   /* ui.backgrounds, "Midnight=lake.jpg;Aurora=sky.jpg" */
    /* Aurora's colours, "#RRGGBB" ("" = as designed), and glass in % (ui.aurora.*) */
    char    aurora_bg[8], aurora_bg2[8], aurora_card[8], aurora_text[8], aurora_accent[8], aurora_accent2[8];
    uint8_t aurora_glass;
} core_cfg_t;

/** Copy of the core settings. */
void core_settings(core_cfg_t *out);
