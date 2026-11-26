#pragma once

#include "esp_event.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Posted on the default event loop whenever a data module has fresh data.
 * The UI (or anything else) subscribes with esp_event_handler_register().
 * No payload: read the data with the module's *_get() function.
 */
ESP_EVENT_DECLARE_BASE(DESK_DATA_EVENT);

typedef enum {
    DESK_DATA_WEATHER = 1,
    DESK_DATA_NEWS,
    DESK_DATA_MAIL,
    DESK_DATA_SPOTIFY,
} desk_data_event_id_t;

#ifdef __cplusplus
}
#endif
