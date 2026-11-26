/*
 * Network on the PC: the host's own connection is used directly, so the data modules
 * fetch from the internet as they do on the device. Wi-Fi settings have no effect.
 */
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "esp_err.h"
#include "esp_log.h"
#include "net.h"
#include "settings.h"

esp_err_t net_init(void)
{
    ESP_LOGI("net", "simulator: using the host network connection");
    return ESP_OK;
}

void net_apply_time_settings(void)
{
    settings_t cfg;
    settings_get(&cfg);
    setenv("TZ", cfg.timezone, 1);
    tzset();
}

void net_apply_wifi_settings(void)
{
}

void net_get_status(net_status_t *out)
{
    settings_t cfg;
    settings_get(&cfg);
    memset(out, 0, sizeof(*out));
    out->started = true;
    out->connected = true;
    out->time_synced = true;
    snprintf(out->ssid, sizeof(out->ssid), "%s", cfg.wifi_ssid[0] ? cfg.wifi_ssid : "Simulator");
    snprintf(out->ip, sizeof(out->ip), "127.0.0.1");
    out->rssi = -40;
}

bool net_is_connected(void)
{
    return true;
}

esp_err_t net_wait_ready(uint32_t timeout_ms)
{
    (void)timeout_ms;
    return ESP_OK;
}
