#pragma once

/* Settings of the core: display brightness, UI theme and dashboard layout. */

#include <stdint.h>

#define CORE_LAYOUT_MAX 200

typedef struct {
    uint8_t brightness;                 /* display.brightness, 0-100 % */
    uint8_t theme;                      /* ui.theme, index into the UI's theme table */
    char    layout[CORE_LAYOUT_MAX];    /* ui.layout, "clock,weather/news"; "" = default */
} core_cfg_t;

/** Copy of the core settings. */
void core_settings(core_cfg_t *out);
