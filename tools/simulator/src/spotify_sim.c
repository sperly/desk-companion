/*
 * Simulator stand-in for components/spotify. The real module needs the device's
 * JPEG decoder and Spotify login, so the simulator always shows the "not set up" state.
 * The rest of the UI (controls, layout, idle text) is the real code.
 */
#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "spotify.h"

static spotify_data_t s_data;

esp_err_t spotify_init(void)
{
    snprintf(s_data.status, sizeof(s_data.status), "Spotify not set up: run tools/spotify_login.py");
    s_data.configured = false;
    return ESP_OK;
}

bool spotify_get(spotify_data_t *out)
{
    *out = s_data;
    return true;
}

void spotify_refresh(void)
{
}

esp_err_t spotify_control(spotify_cmd_t cmd)
{
    (void)cmd;
    return ESP_ERR_INVALID_STATE;
}

uint32_t spotify_copy_art(uint32_t have_id, uint16_t *dst, uint16_t *w, uint16_t *h)
{
    (void)have_id;
    (void)dst;
    (void)w;
    (void)h;
    return 0;
}
