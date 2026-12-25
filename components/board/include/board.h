#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "driver/i2c_master.h"
#include "esp_err.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Native (physical) panel resolution, portrait. */
#define BOARD_PANEL_NATIVE_W 480
#define BOARD_PANEL_NATIVE_H 1920

/**
 * @brief Bring up the board: I2C always, then (optionally) DSI power, touch, display, LVGL.
 *
 * A missing or failing display is NOT an error: the function logs it and
 * returns ESP_OK so the data/communication parts can run headless. Check
 * board_has_display() before touching LVGL. Guard all LVGL access with
 * board_lvgl_lock()/board_lvgl_unlock() (lock returns false when headless).
 *
 * @return ESP_OK, or an error only if the shared I2C bus cannot be created.
 */
esp_err_t board_init(void);

/** @return true if the panel and LVGL are up. */
bool board_has_display(void);

/** Shared I2C bus (touch, audio codec, backlight controller). NULL before board_init(). */
i2c_master_bus_handle_t board_i2c_bus(void);

/** @return the LVGL display (logical landscape resolution after rotation), NULL when headless. */
lv_display_t *board_display(void);

/** Lock/unlock LVGL for calls from other tasks. timeout_ms < 0 waits forever. */
bool board_lvgl_lock(int timeout_ms);
void board_lvgl_unlock(void);

/**
 * Slide from what the panel shows to the screen in `px` (the landscape screen, RGB565,
 * `stride` bytes per row), straight in the panel's frame buffers (board_slide.c). It comes
 * in from the right (dir 1) or the left (-1) in `ms`; the bottom `keep_h` rows stay put.
 * Call from the LVGL task; returns when the slide is over and LVGL has the panel back.
 * false: it could not start (no memory, headless), nothing changed on the panel.
 */
bool board_slide(const void *px, int32_t stride, int dir, int32_t keep_h, uint32_t ms);

/**
 * The same slide with the background standing still (board_slide.c). First hand over the
 * pictures, each turned and kept until the slide: which 0 the screen without its pages (RGB565,
 * the whole screen), 1 the page before and 2 the page after (ARGB8888, w x h at x, y), each
 * `stride` bytes per row; the caller may free a picture once this returns. Then
 * Which 3 is the status strip (ARGB8888), laid over the background after it. Then
 * board_slide_layers() runs the slide and lets go of them, but keeps the background and the
 * page after: px NULL with which 0 uses the background again, with which 1 makes the kept
 * page the next slide's page before (false if there is none). dir 0 lets go of everything.
 * false: no memory or no panel, nothing changed on the panel.
 */
bool board_slide_layer(int which, const void *px, int32_t stride, int32_t x, int32_t y, int32_t w, int32_t h);
bool board_slide_layers(int dir, uint32_t ms);

/** Set backlight brightness, 0-100 percent. */
esp_err_t board_backlight_set(uint8_t percent);

/** @return last brightness set, 0-100 percent. */
uint8_t board_backlight_get(void);

#ifdef __cplusplus
}
#endif
