#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include "esp_err.h"

/*
 * News widget, internal interface between its parts:
 *   news.c          service: fetches and merges the RSS/Atom feeds
 *   news_card.c     the dashboard card and the widget descriptor
 *   news_settings.c settings group (news.*)
 *   news_console.c  serial console command "news"
 *   preview.c       mock headlines for the simulator's screenshots
 */

#ifdef __cplusplus
extern "C" {
#endif

#define NEWS_FEEDS_MAX  384

/** Settings (keys news.*). */
typedef struct {
    char     feeds[NEWS_FEEDS_MAX];     /* RSS/Atom URLs separated by spaces */
    uint8_t  count;                     /* headlines per feed */
    uint16_t refresh_min;
} news_cfg_t;

void news_settings(news_cfg_t *out);

#define NEWS_MAX_ITEMS  30      /* headlines kept after merging all feeds */
#define NEWS_TITLE_MAX  160
#define NEWS_SOURCE_MAX 40

typedef struct {
    char    title[NEWS_TITLE_MAX];      /* headline, UTF-8, " - Source" suffix removed when the source is known */
    char    source[NEWS_SOURCE_MAX];    /* publisher if the feed says so, else "" */
    time_t  published;                  /* 0 if the feed gives no date */
    uint8_t feed;                       /* index into news.feeds */
} news_item_t;

typedef struct {
    time_t      updated;                /* when the data was fetched */
    size_t      count;
    news_item_t items[NEWS_MAX_ITEMS];  /* newest first */
} news_data_t;

/** Start the background task: fetches whenever the network is ready, then every news.refresh_min. */
esp_err_t news_start(void);

/** Copy the latest headlines. Returns false if nothing has been fetched yet. */
bool news_get(news_data_t *out);

/** Fetch again now. Also happens automatically when a news.* setting changes. */
void news_refresh(void);

/* Glue between the parts */
void news_card_push(void);              /* hand the latest headlines to the card */
void news_console(void);                /* register the console command */

#ifdef __cplusplus
}
#endif
