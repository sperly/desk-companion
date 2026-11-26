#pragma once

/*
 * What the Spotify card shows, as published on its topics (spotify_card_push):
 *
 *   ui_publish("spotify", const widget_spotify_t *)          track, position and queue; NULL = nothing yet
 *   ui_publish("spotify.art", const widget_spotify_art_t *)  cover art; NULL = none
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WIDGET_SPOTIFY_QUEUE_MAX 5

/** Topic "spotify". */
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
    } queue[WIDGET_SPOTIFY_QUEUE_MAX];
} widget_spotify_t;

/**
 * Topic "spotify.art": RGB565 little-endian, square. The widget points at the pixels,
 * it does not copy them: they must stay valid until the next "spotify.art".
 */
typedef struct {
    const uint16_t *px;
    uint16_t        w, h;
} widget_spotify_art_t;

#ifdef __cplusplus
}
#endif
