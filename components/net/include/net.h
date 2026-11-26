#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NET_SSID_MAX 33   /* 32 + NUL */
#define NET_PASS_MAX 65   /* 64 + NUL */
#define NET_TZ_MAX   64
#define NET_HOST_MAX 64

/** Network settings (keys wifi.* and time.*). */
typedef struct {
    char wifi_ssid[NET_SSID_MAX];
    char wifi_pass[NET_PASS_MAX];
    char timezone[NET_TZ_MAX];          /* POSIX TZ string */
    char ntp_server[NET_HOST_MAX];
} net_cfg_t;

/** Copy of the network settings. */
void net_settings(net_cfg_t *out);

typedef struct {
    bool    started;          /* Wi-Fi stack is up (link to the C6 works) */
    bool    connected;        /* associated and has an IP address */
    bool    time_synced;      /* SNTP has set the system clock */
    char    ssid[33];
    char    ip[16];
    int8_t  rssi;
    char    cp_fw[24];        /* ESP32-C6 ESP-Hosted firmware version, e.g. "2.0.13", "" if unknown */
} net_status_t;

/**
 * @brief Start Wi-Fi (through the ESP32-C6 via ESP-Hosted), SNTP and reconnect logic.
 *
 * Non-blocking apart from the transport bring-up. Returns an error if the
 * C6 cannot be reached; the rest of the firmware keeps running.
 */
esp_err_t net_init(void);

/** Apply a changed timezone or NTP server. Does not disconnect Wi-Fi. */
void net_apply_time_settings(void);

/** Apply changed Wi-Fi credentials: reconnects to the new network. */
void net_apply_wifi_settings(void);

/** Snapshot of the current connection state. */
void net_get_status(net_status_t *out);

bool net_is_connected(void);

/**
 * @brief Block until Wi-Fi has an IP address AND the clock has been set by SNTP.
 *
 * HTTPS certificate checks need a correct clock, so data modules call this
 * before every fetch. timeout_ms: 0 = poll, UINT32_MAX = wait forever.
 *
 * @return ESP_OK when ready, ESP_ERR_TIMEOUT otherwise
 */
esp_err_t net_wait_ready(uint32_t timeout_ms);

#ifdef __cplusplus
}
#endif
