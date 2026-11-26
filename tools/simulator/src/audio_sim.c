/* Audio on the PC: sounds are announced on the console instead of played. */
#include <stdio.h>

#include "audio.h"
#include "esp_log.h"

esp_err_t audio_init(i2c_master_bus_handle_t i2c_bus)
{
    (void)i2c_bus;
    ESP_LOGI("audio", "simulator: sounds are printed, not played");
    return ESP_OK;
}

bool audio_available(void)
{
    return true;
}

esp_err_t audio_play(sound_id_t id, uint8_t volume_pct)
{
    ESP_LOGI("audio", "play '%s' at %u%%", audio_sound_name(id), volume_pct);
    return ESP_OK;
}
