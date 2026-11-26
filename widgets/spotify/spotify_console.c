/* Serial console command "spotify": now playing, queue, playback and the art cache. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "art_cache.h"
#include "esp_console.h"
#include "sdcard.h"
#include "spotify.h"

static void art_cache_info(void)
{
    size_t files = 0;
    uint64_t bytes = 0;
    if (!sdcard_mounted()) {
        printf("album art cache: no uSD card\n");
    } else if (art_cache_stats(&files, &bytes) == ESP_OK) {
        printf("album art cache: %u files, %llu KB (limit %llu MB) in %s\n", (unsigned)files,
               (unsigned long long)(bytes / 1024), (unsigned long long)(ART_CACHE_MAX_BYTES / (1024 * 1024)),
               ART_CACHE_DIR);
    }
}

static int cmd_spotify(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "refresh") == 0) {
        spotify_refresh();
        printf("polling... run 'spotify' again in a few seconds\n");
        return 0;
    }
    if (argc == 2 && (strcmp(argv[1], "playpause") == 0 || strcmp(argv[1], "next") == 0 ||
                      strcmp(argv[1], "prev") == 0)) {
        const spotify_cmd_t cmd = strcmp(argv[1], "playpause") == 0 ? SPOTIFY_CMD_PLAY_PAUSE
                                : strcmp(argv[1], "next") == 0     ? SPOTIFY_CMD_NEXT
                                                                   : SPOTIFY_CMD_PREVIOUS;
        if (spotify_control(cmd) != ESP_OK) {
            printf("not set up: set spotify.client_id and spotify.refresh_token\n");
            return 1;
        }
        printf("sent; run 'spotify' again in a few seconds\n");
        return 0;
    }
    if (argc > 1) {
        printf("usage: spotify [refresh|playpause|next|prev]\n");
        return 1;
    }
    spotify_data_t *d = malloc(sizeof(*d));
    if (!d) {
        return 1;
    }
    spotify_get(d);
    printf("configured: %s, connected: %s\n", d->configured ? "yes" : "no", d->connected ? "yes" : "no");
    if (d->status[0]) {
        printf("status: %s\n", d->status);
    }
    if (d->updated) {
        const long age = (long)(time(NULL) - d->updated);
        printf("(updated %ld min %ld s ago)\n", age / 60, age % 60);
    }
    if (d->has_track) {
        printf("%s %s - %s (%s) %u:%02u / %u:%02u\n", d->playing ? "playing:" : "paused:",
               d->now.artists, d->now.title, d->now.album,
               (unsigned)(d->position_s / 60), (unsigned)(d->position_s % 60),
               (unsigned)(d->length_s / 60), (unsigned)(d->length_s % 60));
        for (size_t i = 0; i < d->queue_n; i++) {
            printf("  next %u: %s - %s\n", (unsigned)i + 1, d->queue[i].artists, d->queue[i].title);
        }
    } else if (d->configured && d->connected) {
        printf("nothing playing\n");
    }
    printf("cover art: %s\n", d->art_id ? "loaded" : "none");
    art_cache_info();
    free(d);
    return 0;
}

void spotify_console(void)
{
    const esp_console_cmd_t cmd = {
        .command = "spotify",
        .help = "Now playing, queue and art cache; refresh | playpause | next | prev",
        .hint = "[refresh|playpause|next|prev]",
        .func = cmd_spotify,
    };
    esp_console_cmd_register(&cmd);
}
