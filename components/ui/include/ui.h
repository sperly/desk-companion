#pragma once

/*
 * DeskCompanion user interface: the dashboard pages, status strip and settings sheets.
 * The widget cards themselves live in widgets/ and use ui_widget.h.
 *
 * All functions must be called with the LVGL lock held (board_lvgl_lock) on the
 * device. The code depends on LVGL and the settings registry only, so it also runs
 * in the PC simulator.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include "ui_widget.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Build the screens on the active LVGL screen. Theme index = settings `ui.theme`. */
void ui_init(int theme);

/* ---- Themes ---- */

int         ui_theme_count(void);
const char *ui_theme_name(int idx);         /* display name, "Midnight" */
const char *ui_theme_description(int idx);  /* one line */
void        ui_set_theme(int idx);          /* switches everything live */
int         ui_get_theme(void);

/*
 * Background images. Each theme can show an image instead of its own background: the
 * setting ui.backgrounds maps theme names to file names, "Midnight=lake.jpg;Aurora=sky.jpg".
 * The host lists and decodes the files (ui_host_t.bg_list, bg_load); the user picks them in
 * Settings > Theme > Background. Call ui_background_reload() when ui.backgrounds changes.
 */
#define UI_BG_NAME_MAX 64
void ui_background_reload(void);

/* Aurora's colours and glass, settings ui.aurora.* (Settings > Theme > Aurora). Call
 * ui_aurora_reload() when one of them changes. */
void ui_aurora_reload(void);

/* ---- Pages ---- */

int  ui_page_count(void);
void ui_show_page(int idx);
void ui_swipe(int dir);                 /* as a swipe: slide to the next (1) or previous (-1) page */
int  ui_current_page(void);

/* ---- Dashboard layout ---- */

/*
 * The widgets compiled in, and which of them sit on which page. The layout text is the
 * setting ui.layout: widget names left to right, pages separated by '/', for example
 * "clock,weather,mail/spotify,news". "" means the default layout. Widgets left out are
 * hidden. The user changes it in Settings > Dashboard and by dragging cards (hold a
 * card's top-right corner); those changes are saved to the setting ui.layout.
 */
int         ui_widget_count(void);
const char *ui_widget_name(int idx);          /* "clock", as used in ui.layout */
const char *ui_widget_title(int idx);         /* "Clock" */
const char *ui_widget_description(int idx);
/** Show a layout (does not save it). Unknown names are skipped. false: nothing usable, default shown. */
bool        ui_set_layout(const char *layout);
void        ui_get_layout(char *out, size_t out_size);

/** Wi-Fi indicator in the status strip. */
void ui_update_status(bool wifi_connected, const char *ssid);

/* ---- Host ---- */

/**
 * What the UI needs from the device. Settings are read and written through the
 * settings registry; the host applies them with its own listeners (theme, brightness,
 * layout). Fill it in before ui_init(). Every field may be NULL.
 */
typedef struct {
    /* The LVGL lock, for ui_lock() in other tasks. lock() returns false on timeout. */
    bool (*lock)(void);
    void (*unlock)(void);
    /* Import DESK.CFG from the uSD card (see main/sd_config.h). Writes a one-line result. */
    void (*import_sd_config)(char *msg, size_t msg_size);
    /* Background images: list the file names (returns how many), and decode one to
     * w x h RGB565 pixels covering the screen. bg_load writes a short reason to err. */
    int  (*bg_list)(char (*names)[UI_BG_NAME_MAX], int max);
    bool (*bg_load)(const char *name, uint16_t *px, int w, int h, char *err, size_t err_size);
    /* A page slide from what the panel shows to the screen in px (RGB565, stride bytes per
     * row), coming in from the right (dir 1) or left (-1) in ms; the bottom keep_h rows stay
     * put. Returns when it is over; false if it could not start (the page then just changes). */
    bool (*slide)(const void *px, int32_t stride, int dir, int32_t keep_h, uint32_t ms);
    /* The same with the background standing still: hand over the screen without its pages
     * (which 0, RGB565, whole screen) and the pages before (1) and after (2) as ARGB8888
     * pictures w x h at x, y, and the status strip (3, ARGB8888) to lay over the background;
     * then slide_layers() runs it and lets go of them, keeping the background and the page
     * after: px NULL reuses them (which 0, and 1 as the next page before; false: none).
     * dir 0 lets go of all. Used when the background changes from left to right. Optional. */
    bool (*slide_layer)(int which, const void *px, int32_t stride, int32_t x, int32_t y, int32_t w, int32_t h);
    bool (*slide_layers)(int dir, uint32_t ms);
} ui_host_t;

void ui_set_host(const ui_host_t *host);

/* ---- Settings (touch) ---- */

void ui_settings_open(void);                    /* settings sheet, opened by the gear button */
bool ui_settings_page_open(const char *name);   /* a settings sheet by widget or page name; false if none */
int  ui_settings_page_count(void);              /* cards on the Settings screen with a sheet ... */
const char *ui_settings_page_name(int idx);     /* ... and their names, for the screenshots */
void ui_widgets_open(void);                     /* which widgets are on the dashboard */
void ui_backgrounds_open(void);                 /* background image of the current theme */
void ui_aurora_open(void);                      /* Aurora's colours, glass and image (Aurora only) */
void ui_close_sheets(void);                     /* hide every settings sheet */

#ifdef __cplusplus
}
#endif
