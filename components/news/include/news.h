#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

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
esp_err_t news_init(void);

/** Copy the latest headlines. Returns false if nothing has been fetched yet. */
bool news_get(news_data_t *out);

/** Fetch again now. Also happens automatically when a news.* setting changes. */
void news_refresh(void);

#ifdef __cplusplus
}
#endif
