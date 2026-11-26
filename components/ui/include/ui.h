#pragma once

/*
 * DeskCompanion user interface.
 *
 * All functions must be called with the LVGL lock held (board_lvgl_lock) on the
 * device. The code only depends on LVGL and the plain data structs of the data
 * modules, so it also builds on a PC for design previews (tools/preview).
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include "mail.h"
#include "news.h"
#include "weather.h"

#ifdef __cplusplus
extern "C" {
#endif

#define UI_QUEUE_MAX 5

/** Playback buttons on the Spotify card. */
typedef enum {
    UI_SPOTIFY_PLAY_PAUSE,
    UI_SPOTIFY_NEXT,
    UI_SPOTIFY_PREVIOUS,
} ui_spotify_cmd_t;

/** Spotify state as the UI needs it (filled by the Spotify module). */
typedef struct {
    bool     valid;                 /* false: nothing loaded on a device (idle text shown) */
    bool     playing;
    char     status[64];            /* shown instead of the idle text, "" = none */
    char     title[96];
    char     artist[96];            /* artists or show name */
    char     album[96];
    uint32_t pos_s;
    uint32_t len_s;
    size_t   queue_n;
    struct {
        char title[96];
        char artist[96];
    } queue[UI_QUEUE_MAX];
} ui_spotify_t;

/** Build the screens on the active LVGL screen. Theme index = settings `ui.theme`. */
void ui_init(int theme);

/* ---- Themes ---- */

int         ui_theme_count(void);
const char *ui_theme_name(int idx);         /* display name, "Midnight" */
const char *ui_theme_description(int idx);  /* one line */
void        ui_set_theme(int idx);          /* switches everything live */
int         ui_get_theme(void);

/* ---- Pages ---- */

int  ui_page_count(void);
void ui_show_page(int idx);
int  ui_current_page(void);

/* ---- Data (copy of the module data, safe to pass stack/temporary memory) ---- */

void ui_update_clock(const struct tm *now);
void ui_update_weather(const weather_data_t *w);        /* NULL: no data yet */
void ui_update_news(const news_data_t *n);
void ui_update_mail(const mail_data_t *m);
void ui_update_spotify(const ui_spotify_t *s);

/**
 * Cover art, RGB565 little-endian, square. NULL (or 0 size) hides the art.
 * The pixels must stay valid until the next call: the UI points at them, it does not copy.
 */
void ui_update_spotify_art(const uint16_t *px, uint16_t w, uint16_t h);

/** Wi-Fi indicator in the status strip. */
void ui_update_status(bool wifi_connected, const char *ssid);

/* ---- Settings (touch) ---- */

/** Result of a place search. Called once per request, with the LVGL lock held. */
typedef void (*ui_search_result_t)(bool ok, const weather_place_t *places, size_t count);

/**
 * Device services used by the settings screens. The UI never touches settings
 * storage, the network or the weather module itself. The host (main/ui_bridge.c,
 * or the PC preview) fills in every field before ui_init().
 */
typedef struct {
    void (*set_theme)(int idx);
    void (*set_brightness)(int percent);                    /* 10-100 */
    int  (*get_brightness)(void);
    void (*get_location)(char *out, size_t out_size);       /* current place name, "" if none */
    /* Start a place search and return at once. The host calls done() later, with the LVGL lock held. */
    void (*search_places)(const char *query, ui_search_result_t done);
    void (*select_place)(const weather_place_t *place);
    /* Playback button. Returns at once; the host sends the command in the background. May be NULL. */
    void (*spotify_control)(ui_spotify_cmd_t cmd);
} ui_host_t;

void ui_set_host(const ui_host_t *host);
void ui_settings_open(void);                    /* settings sheet, opened by the gear button */
void ui_location_open(const char *query);       /* place picker; a non-empty query is searched at once */
void ui_close_sheets(void);                     /* hide the settings and place sheets */

#ifdef __cplusplus
}
#endif
