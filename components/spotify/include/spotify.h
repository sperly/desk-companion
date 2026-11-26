#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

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
esp_err_t spotify_init(void);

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

#ifdef __cplusplus
}
#endif
