#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NET_SSID_MAX 33   /* 32 + NUL */
#define NET_PASS_MAX 65   /* 64 + NUL */
#define NET_TZ_MAX   64
#define NET_HOST_MAX 64
#define NET_CITY_MAX 24

/** Network settings (keys wifi.* and time.*). */
typedef struct {
    char wifi_ssid[NET_SSID_MAX];
    char wifi_pass[NET_PASS_MAX];
    char timezone[NET_TZ_MAX];          /* POSIX TZ string */
    char tz_city[NET_CITY_MAX];         /* the city picked for it in Settings (several share a rule) */
    char ntp_server[NET_HOST_MAX];
} net_cfg_t;

/** Copy of the network settings. */
void net_settings(net_cfg_t *out);

/** A city and its time zone, for the timezone picker and the world clock. */
typedef struct {
    const char *name;           /* "New York" */
    const char *tz;             /* POSIX TZ rule, e.g. "EST5EDT,M3.2.0,M11.1.0" */
} net_zone_t;

#define NET_ZONE_N 51
extern const net_zone_t net_zones[];    /* alphabetical; the world clock stores indexes into it */
extern const int net_zone_count;        /* NET_ZONE_N */

typedef struct {
    bool    started;          /* Wi-Fi stack is up (link to the C6 works) */
    bool    connected;        /* associated and has an IP address */
    bool    time_synced;      /* SNTP has set the system clock */
    char    ssid[33];
    char    ip[16];
    int8_t  rssi;
    char    cp_fw[24];        /* ESP32-C6 ESP-Hosted firmware version, e.g. "2.0.13", "" if unknown */
    time_t  synced_at;        /* when NTP last set the clock, 0 = never */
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

/** A network found by net_scan(). */
typedef struct {
    char   ssid[NET_SSID_MAX];
    int8_t rssi;              /* dBm */
    bool   secure;            /* needs a password */
} net_ap_t;

/**
 * @brief Scan for Wi-Fi networks. Blocks for a few seconds: call it from a task of its own.
 *
 * Each name once (the strongest), strongest first, hidden networks left out. Pauses the
 * reconnect attempts while it runs.
 *
 * @return ESP_OK, ESP_ERR_INVALID_STATE (Wi-Fi not started), or the driver's error
 */
esp_err_t net_scan(net_ap_t *out, size_t max, size_t *count);

/**
 * @brief Block until Wi-Fi has an IP address AND the clock has been set by SNTP.
 *
 * HTTPS certificate checks need a correct clock, so data modules call this
 * before every fetch. timeout_ms: 0 = poll, UINT32_MAX = wait forever.
 *
 * @return ESP_OK when ready, ESP_ERR_TIMEOUT otherwise
 */
esp_err_t net_wait_ready(uint32_t timeout_ms);

/**
 * @brief Update the ESP32-C6's firmware, then restart the P4 (does not return on success).
 *
 * @param where the C6 app image (.bin): an http(s):// URL or a file path (/sdcard/...)
 * @return why it did not happen; the C6 then keeps the firmware it has
 */
esp_err_t net_cp_update(const char *where);

#ifdef __cplusplus
}
#endif
