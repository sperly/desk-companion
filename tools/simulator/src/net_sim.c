/*
 * Network on the PC: the host's own connection is used directly, so the data modules
 * fetch from the internet as they do on the device. Wi-Fi settings have no effect, and
 * a scan finds a few made-up networks.
 */
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "esp_err.h"
#include "esp_log.h"
#include "net.h"

esp_err_t net_init(void)
{
    ESP_LOGI("net", "simulator: using the host network connection");
    return ESP_OK;
}

void net_apply_time_settings(void)
{
    net_cfg_t cfg;
    net_settings(&cfg);
    setenv("TZ", cfg.timezone, 1);
    tzset();
}

void net_apply_wifi_settings(void)
{
}

void net_get_status(net_status_t *out)
{
    net_cfg_t cfg;
    net_settings(&cfg);
    memset(out, 0, sizeof(*out));
    out->started = true;
    out->connected = true;
    out->time_synced = true;
    snprintf(out->ssid, sizeof(out->ssid), "%s", cfg.wifi_ssid[0] ? cfg.wifi_ssid : "Simulator");
    snprintf(out->ip, sizeof(out->ip), "127.0.0.1");
    out->rssi = -40;
    out->synced_at = time(NULL) - 12 * 60;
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

esp_err_t net_scan(net_ap_t *out, size_t max, size_t *count)
{
    static const net_ap_t found[] = {
        { "Lindgren 5G", -48, true }, { "Lindgren", -55, true }, { "Office-Guest", -63, false },
        { "TeliaGateway58-2.4GHz", -71, true }, { "Pixel_8213", -77, true }, { "Neighbour", -84, true },
    };
    *count = 0;
    for (size_t i = 0; i < sizeof(found) / sizeof(found[0]) && *count < max; i++) {
        out[(*count)++] = found[i];
    }
    return ESP_OK;
}
