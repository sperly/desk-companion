#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Where the uSD card's FAT volume appears. */
#define SDCARD_MOUNT_POINT "/sdcard"

typedef struct {
    char name[9];           /** product name from the card's CID */
    uint64_t total_bytes;
    uint64_t free_bytes;
} sdcard_info_t;

/**
 * @brief Power the uSD slot and mount its FAT volume at SDCARD_MOUNT_POINT.
 *
 * Uses SDMMC slot 0, 4-bit bus, with the uSD IO voltage from on-chip LDO channel 4.
 * Slot 0 uses fixed IO MUX pins on the ESP32-P4 (D0 39, D1 40, D2 41, D3 42, CLK 43, CMD 44).
 * Safe to call when no card is inserted: it returns an error and nothing stays powered.
 *
 * @return ESP_OK, ESP_ERR_INVALID_STATE if already mounted, or the error from the SD or FAT layer.
 */
esp_err_t sdcard_mount(void);

/** Unmount and power the slot down. */
esp_err_t sdcard_unmount(void);

/** @return true while the FAT volume is mounted. */
bool sdcard_mounted(void);

/** Card name and free space. ESP_ERR_INVALID_STATE if not mounted. */
esp_err_t sdcard_get_info(sdcard_info_t *out);

#ifdef __cplusplus
}
#endif
