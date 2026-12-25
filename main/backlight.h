#pragma once

/*
 * The backlight follows Settings > Schedule: lit at display.brightness while the schedule
 * (display.on_from / display.on_until) says so, and the rest of the day for two minutes after
 * the last touch. The touch that lights a dark screen does nothing else.
 */

#include <stddef.h>

/** Light the screen and start following the schedule and the touches. After ui_bridge_start(). */
void backlight_start(void);

/** Apply a change of display.* at once. */
void backlight_apply(void);

/** One line for the console, e.g. "lit, schedule 07:00-22:00". */
void backlight_describe(char *out, size_t n);
