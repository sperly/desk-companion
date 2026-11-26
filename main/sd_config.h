#pragma once

#include "esp_err.h"

/** Settings file on the uSD card. 8.3 name so it works without FAT long file names. */
#define SD_CONFIG_PATH     "/sdcard/DESK.CFG"
/** Where the file is moved when some lines could not be applied. */
#define SD_CONFIG_ERR_PATH "/sdcard/DESK.ERR"

/**
 * @brief Import settings from SD_CONFIG_PATH, one time.
 *
 * The file holds "key=value" lines using the console's setting names, for example
 * "mail.user=...", "mail.pass=...", "spotify.client_id=..." and "spotify.refresh_token=..."
 * (tools/DESK.CFG.example lists them). An empty value ("key=") is skipped, so a template
 * line left blank never clears a stored setting. Blank lines and lines
 * starting with '#' are skipped; spaces around key and value are trimmed. Each value
 * goes through settings_set_value(), so it is validated and saved to NVS. A key no
 * settings group knows (a widget that is not built in) is skipped with a warning and
 * does not count as failed.
 *
 * The file is a one-time import, not a live source: NVS stays the source of truth
 * (Spotify may rotate the refresh token later). When every line applies, the file is
 * deleted so secrets do not stay on the card. When any line fails, it is renamed to
 * SD_CONFIG_ERR_PATH so it is not re-applied on the next boot and can be fixed.
 *
 * @param applied  optional, number of settings applied
 * @param failed   optional, number of lines rejected
 * @return ESP_OK (also when some lines failed), ESP_ERR_NOT_FOUND if there is no file,
 *         ESP_ERR_INVALID_STATE if no card is mounted.
 */
esp_err_t sd_config_import(int *applied, int *failed);
