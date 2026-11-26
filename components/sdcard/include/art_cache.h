#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "sdcard.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Folder on the uSD card that holds cached album art. */
#define ART_CACHE_DIR SDCARD_MOUNT_POINT "/art"

/** Upper bound for the cache; the oldest files are removed when a store goes over it. */
#define ART_CACHE_MAX_BYTES (64ULL * 1024 * 1024)

/**
 * @brief Store an image under a key (for example the artwork URL).
 *
 * The data is written to a temporary file and renamed, so an interrupted write never
 * leaves a partial image behind. Older entries are removed to stay under ART_CACHE_MAX_BYTES.
 * Needs the uSD card mounted (ESP_ERR_INVALID_STATE otherwise).
 */
esp_err_t art_cache_put(const char *key, const void *data, size_t len);

/**
 * @brief Read an image back. On success *data is a heap buffer (PSRAM when available)
 * that the caller frees with free(). ESP_ERR_NOT_FOUND if the key is not cached.
 */
esp_err_t art_cache_get(const char *key, uint8_t **data, size_t *len);

/** Remove one entry. ESP_ERR_NOT_FOUND if the key is not cached. */
esp_err_t art_cache_remove(const char *key);

/** Number of cached images and their total size in bytes. */
esp_err_t art_cache_stats(size_t *count, uint64_t *bytes);

#ifdef __cplusplus
}
#endif
