/*
 * The simulator has no uSD card, so the album art cache is off: every cover is
 * downloaded again on each track change. The real module behaves the same way
 * when no card is inserted.
 */
#include "art_cache.h"
#include "esp_err.h"
#include "sdcard.h"

bool sdcard_mounted(void)
{
    return false;
}

esp_err_t art_cache_put(const char *key, const void *data, size_t len)
{
    (void)key;
    (void)data;
    (void)len;
    return ESP_ERR_INVALID_STATE;
}

esp_err_t art_cache_get(const char *key, uint8_t **data, size_t *len)
{
    (void)key;
    (void)data;
    (void)len;
    return ESP_ERR_NOT_FOUND;
}
