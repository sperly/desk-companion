#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "driver/i2c_master.h"
#include "esp_err.h"
#include "settings.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Initialise I2S + ES8311 codec and start the playback task.
 *
 * @param i2c_bus  shared I2C bus (the codec answers at 0x18)
 * @return ESP_OK, or ESP_ERR_NOT_FOUND if no codec answers (the rest of the
 *         firmware keeps running; audio_play() then returns an error)
 */
esp_err_t audio_init(i2c_master_bus_handle_t i2c_bus);

/** @return true once the codec is initialised. */
bool audio_available(void);

/** Queue a sound for playback (non-blocking). volume_pct is 0-100. */
esp_err_t audio_play(sound_id_t id, uint8_t volume_pct);

/** Play the configured mail notification (honours enabled/sound/volume settings). */
esp_err_t audio_notify_mail(void);

/** Human readable name of a sound. */
const char *audio_sound_name(sound_id_t id);

#ifdef __cplusplus
}
#endif
