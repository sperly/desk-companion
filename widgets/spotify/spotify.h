#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include "esp_err.h"

/*
 * Spotify widget, internal interface between its parts:
 *   spotify.c          service: polls the Web API, playback commands, cover art (PKCE, no secret)
 *   art_cache.c        cover art cache on the uSD card
 *   spotify_card.c     the dashboard card and the widget descriptor (spotify_ui.h: what it shows)
 *   spotify_settings.c settings group (spotify.*) and the Settings card and sheet
 *   spotify_console.c  serial console command "spotify"
 *   preview.c          mock playback for the simulator's screenshots
 */

#ifdef __cplusplus
extern "C" {
#endif

#define SPOTIFY_ID_MAX       40
#define SPOTIFY_TOKEN_MAX    256

/** Settings (keys spotify.*). */
typedef struct {
    char     client_id[SPOTIFY_ID_MAX];         /* empty = Spotify off */
    char     refresh_token[SPOTIFY_TOKEN_MAX];  /* from tools/spotify_login.py */
    uint16_t poll_s;                            /* now playing poll interval */
} spotify_cfg_t;

void spotify_settings(spotify_cfg_t *out);

#define SPOTIFY_TEXT_MAX     96
#define SPOTIFY_QUEUE_MAX    5
#define SPOTIFY_ART_MAX_PX   320    /* largest cover art accepted; Spotify's 300 px image is used */

typedef enum {
    SPOTIFY_CMD_PLAY_PAUSE,
    SPOTIFY_CMD_NEXT,
    SPOTIFY_CMD_PREVIOUS,
} spotify_cmd_t;

typedef struct {
    char title[SPOTIFY_TEXT_MAX];
    char artists[SPOTIFY_TEXT_MAX];         /* "A, B" */
    char album[SPOTIFY_TEXT_MAX];           /* album name, or show name for podcasts */
} spotify_track_t;

/** Snapshot of the Spotify state. Metadata only; the cover art is fetched with spotify_copy_art(). */
typedef struct {
    bool     configured;                    /* client id and refresh token are set */
    bool     connected;                     /* the last poll reached Spotify */
    bool     has_track;                     /* something is loaded on a device */
    bool     playing;
    char     status[64];                    /* "" when all is well, else a short reason */
    spotify_track_t now;
    uint32_t position_s;
    uint32_t length_s;
    size_t   queue_n;
    spotify_track_t queue[SPOTIFY_QUEUE_MAX];
    uint32_t art_id;                        /* changes with the cover art; 0 = no art */
    time_t   updated;                       /* last successful poll, 0 = never */
} spotify_data_t;

/** Start the background task. Does nothing useful until client id and refresh token are set. */
esp_err_t spotify_start(void);

/** Copy the latest snapshot. Always returns true (check configured/status for the state). */
bool spotify_get(spotify_data_t *out);

/** Poll now (also happens when a Spotify setting changes). */
void spotify_refresh(void);

/** Queue a playback command. Returns at once; the request runs in the Spotify task. */
esp_err_t spotify_control(spotify_cmd_t cmd);

/**
 * Cover art as RGB565 (little-endian), square. Copies the pixels only when the art id
 * differs from have_id. dst must hold SPOTIFY_ART_MAX_PX * SPOTIFY_ART_MAX_PX pixels.
 * Returns the current art id (0 = no art); w and h are set when pixels were copied.
 */
uint32_t spotify_copy_art(uint32_t have_id, uint16_t *dst, uint16_t *w, uint16_t *h);

/** One line on how the account is doing ("Connected", "Sign-in failed ..."). */
void spotify_status_text(char *out, size_t n);

/* Glue between the parts */
struct ui_settings_page;
extern const struct ui_settings_page spotify_settings_page;
void spotify_card_push(void);           /* hand the latest snapshot and cover art to the card */
void spotify_console(void);             /* register the console command */
void spotify_preview_set(const spotify_data_t *d);  /* simulator screenshots: show this without Spotify */

#ifdef __cplusplus
}
#endif
