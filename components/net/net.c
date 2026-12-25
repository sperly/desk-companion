/*
 * Networking: Wi-Fi station through the ESP32-C6 (ESP-Hosted over SDIO,
 * exposed as the normal esp_wifi API by esp_wifi_remote), auto-reconnect,
 * time sync (SNTP) and timezone.
 *
 * SNTP is a small client on the BSD socket API. lwIP's built-in SNTP client
 * never accepted replies from the configured server on this board, while a
 * plain NTP request over the same socket layer gets a valid answer.
 */

#include "net.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include "esp_check.h"
#include "esp_event.h"
#include "esp_hosted.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "settings.h"

static const char *TAG = "net";

#define RECONNECT_MIN_MS     2000
#define RECONNECT_MAX_MS     30000

#define NTP_PORT             "123"
#define NTP_PKT_LEN          48
#define NTP_UNIX_OFFSET      2208988800ULL   /* seconds between 1900 and 1970 */
#define NTP_REPLY_TIMEOUT_S  4
#define NTP_RESYNC_MS        (60 * 60 * 1000)
#define NTP_RETRY_MS         (30 * 1000)
#define NTP_OFFLINE_POLL_MS  5000

static net_status_t s_status;
static esp_timer_handle_t s_reconnect_timer;
static uint32_t s_backoff_ms = RECONNECT_MIN_MS;
static esp_netif_t *s_netif;
static TaskHandle_t s_sntp_task;
static TaskHandle_t s_worker;           /* see worker_task() */
static void worker_task(void *arg);
static volatile bool s_apply_pending;
static volatile int8_t s_rssi;
static volatile int s_rssi_fails;
static EventGroupHandle_t s_ready_bits;
#define BIT_CONNECTED   BIT0
#define BIT_TIME_SYNCED BIT1

/* ------------------------------------------------------------------ SNTP --- */

static uint32_t be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

/* One request/response exchange with an NTP server. */
static esp_err_t ntp_query(const char *host, struct timeval *out)
{
    struct addrinfo hints = { .ai_family = AF_INET, .ai_socktype = SOCK_DGRAM };
    struct addrinfo *res = NULL;
    if (getaddrinfo(host, NTP_PORT, &hints, &res) != 0 || res == NULL) {
        return ESP_ERR_NOT_FOUND;
    }

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        freeaddrinfo(res);
        return ESP_ERR_NO_MEM;
    }
    struct timeval rcv_to = { .tv_sec = NTP_REPLY_TIMEOUT_S };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &rcv_to, sizeof(rcv_to));

    uint8_t req[NTP_PKT_LEN] = { 0 };
    req[0] = 0x1b;                                   /* LI=0, VN=3, mode=3 (client) */
    for (int i = 40; i < NTP_PKT_LEN; i++) {         /* transmit timestamp, echoed back as originate */
        req[i] = (uint8_t)esp_random();
    }

    uint8_t rsp[NTP_PKT_LEN] = { 0 };
    ssize_t n = -1;
    if (sendto(fd, req, sizeof(req), 0, res->ai_addr, res->ai_addrlen) == (ssize_t)sizeof(req)) {
        n = recv(fd, rsp, sizeof(rsp), 0);
    }
    close(fd);
    freeaddrinfo(res);

    if (n != NTP_PKT_LEN) {
        return ESP_ERR_TIMEOUT;
    }
    const uint8_t leap = rsp[0] >> 6;
    const uint8_t mode = rsp[0] & 0x07;
    if (mode != 4 || leap == 3 || rsp[1] == 0) {     /* server reply, synchronised, not kiss-of-death */
        return ESP_ERR_INVALID_RESPONSE;
    }
    if (memcmp(rsp + 24, req + 40, 8) != 0) {        /* originate must echo our transmit timestamp */
        return ESP_ERR_INVALID_RESPONSE;
    }

    const uint64_t secs = be32(rsp + 40);
    const uint32_t frac = be32(rsp + 44);
    out->tv_sec = (time_t)(secs - NTP_UNIX_OFFSET);
    out->tv_usec = (suseconds_t)(((uint64_t)frac * 1000000ULL) >> 32);
    return ESP_OK;
}

static esp_err_t ntp_sync_once(const char *host)
{
    struct timeval tv;
    esp_err_t err = ntp_query(host, &tv);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "SNTP '%s' failed: %s", host, esp_err_to_name(err));
        return err;
    }
    settimeofday(&tv, NULL);
    s_status.time_synced = true;
    s_status.synced_at = tv.tv_sec;
    xEventGroupSetBits(s_ready_bits, BIT_TIME_SYNCED);

    struct tm tm;
    localtime_r(&tv.tv_sec, &tm);
    ESP_LOGI(TAG, "Time synced from %s: %04d-%02d-%02d %02d:%02d:%02d", host, tm.tm_year + 1900, tm.tm_mon + 1,
             tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
    return ESP_OK;
}

static void sntp_task(void *arg)
{
    for (;;) {
        uint32_t wait_ms = NTP_OFFLINE_POLL_MS;
        if (s_status.connected) {
            net_cfg_t cfg;
            net_settings(&cfg);
            wait_ms = ntp_sync_once(cfg.ntp_server) == ESP_OK ? NTP_RESYNC_MS : NTP_RETRY_MS;
        }
        /* Woken early by a (re)connect or a settings change. */
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(wait_ms));
    }
}

static void sntp_kick(void)
{
    if (s_sntp_task) {
        xTaskNotifyGive(s_sntp_task);
    }
}

static void apply_timezone(const net_cfg_t *cfg)
{
    setenv("TZ", cfg->timezone, 1);
    tzset();
}

/* ------------------------------------------------------------------ Wi-Fi --- */

static volatile bool s_scanning;    /* a scan is running: connecting now would fail it */

static void schedule_reconnect(void);

static void reconnect_cb(void *arg)
{
    if (s_scanning) {
        schedule_reconnect();           /* net_scan() reconnects when it is done */
        return;
    }
    esp_wifi_connect();
}

static void schedule_reconnect(void)
{
    esp_timer_stop(s_reconnect_timer);
    esp_timer_start_once(s_reconnect_timer, (uint64_t)s_backoff_ms * 1000);
    s_backoff_ms = s_backoff_ms * 2 > RECONNECT_MAX_MS ? RECONNECT_MAX_MS : s_backoff_ms * 2;
}

static esp_err_t configure_sta(const net_cfg_t *cfg)
{
    wifi_config_t wc = { 0 };
    strlcpy((char *)wc.sta.ssid, cfg->wifi_ssid, sizeof(wc.sta.ssid));
    strlcpy((char *)wc.sta.password, cfg->wifi_pass, sizeof(wc.sta.password));
    wc.sta.threshold.authmode = cfg->wifi_pass[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    wc.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
    wc.sta.pmf_cfg.capable = true;
    /* Of several access points with this name (a mesh, a repeater), the strongest, not
     * the first one heard. */
    wc.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    wc.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    return esp_wifi_set_config(WIFI_IF_STA, &wc);
}

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT) {
        switch (id) {
        case WIFI_EVENT_STA_START: {
            net_cfg_t cfg;
            net_settings(&cfg);
            if (cfg.wifi_ssid[0]) {
                esp_wifi_connect();
            } else {
                ESP_LOGW(TAG, "No Wi-Fi SSID configured (serial console: wifi <ssid> <password>)");
            }
            break;
        }
        case WIFI_EVENT_STA_CONNECTED: {
            const wifi_event_sta_connected_t *ev = data;
            ESP_LOGI(TAG, "Associated (channel %u, access point %02x:%02x:%02x:%02x:%02x:%02x)",
                     (unsigned)ev->channel, ev->bssid[0], ev->bssid[1], ev->bssid[2], ev->bssid[3],
                     ev->bssid[4], ev->bssid[5]);
            break;
        }
        case WIFI_EVENT_STA_DISCONNECTED: {
            const wifi_event_sta_disconnected_t *ev = data;
            s_status.connected = false;
            s_status.ip[0] = 0;
            xEventGroupClearBits(s_ready_bits, BIT_CONNECTED);
            ESP_LOGW(TAG, "Disconnected (reason %d), retry in %u ms", ev->reason, (unsigned)s_backoff_ms);
            net_cfg_t cfg;
            net_settings(&cfg);
            if (cfg.wifi_ssid[0]) {
                schedule_reconnect();
            }
            break;
        }
        default:
            break;
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *ev = data;
        snprintf(s_status.ip, sizeof(s_status.ip), IPSTR, IP2STR(&ev->ip_info.ip));
        s_status.connected = true;
        xEventGroupSetBits(s_ready_bits, BIT_CONNECTED);
        s_backoff_ms = RECONNECT_MIN_MS;
        ESP_LOGI(TAG, "Got IP %s", s_status.ip);
        sntp_kick();
        s_rssi = 0;
        s_rssi_fails = 0;               /* a new link: ask the C6 again */
        if (s_worker) {
            xTaskNotifyGive(s_worker);
        }
    }
}

static void log_coprocessor_version(void)
{
    esp_hosted_coprocessor_fwver_t v = { 0 };
    if (esp_hosted_get_coprocessor_fwversion(&v) == 0) {
        snprintf(s_status.cp_fw, sizeof(s_status.cp_fw), "%u.%u.%u", (unsigned)v.major1, (unsigned)v.minor1,
                 (unsigned)v.patch1);
        ESP_LOGI(TAG, "ESP32-C6 co-processor firmware: ESP-Hosted %s", s_status.cp_fw);
        ESP_LOGI(TAG, "ESP32-P4 host library:         ESP-Hosted %u.%u.%u", ESP_HOSTED_VERSION_MAJOR_1,
                 ESP_HOSTED_VERSION_MINOR_1, ESP_HOSTED_VERSION_PATCH_1);
    } else {
        ESP_LOGW(TAG, "Could not read the C6 firmware version: it needs ESP-Hosted 3.x (c6ota updates it)");
    }
}

/* ------------------------------------------------------------------ API --- */

static void on_setting_changed(const char *key, void *ctx)
{
    if (strncmp(key, "wifi.", 5) == 0) {
        /* Not here: the caller may be the UI, and the C6 can take seconds to answer. A
         * password and a name saved together are applied once. */
        s_apply_pending = true;
        if (s_worker) {
            xTaskNotifyGive(s_worker);
        }
    } else if (strcmp(key, "time.ntp") == 0) {
        net_apply_time_settings();      /* asks the new server at once */
    } else if (strcmp(key, "time.tz") == 0) {
        net_cfg_t cfg;                  /* the clock is still right: no need to ask NTP */
        net_settings(&cfg);
        apply_timezone(&cfg);
    }
}

esp_err_t net_init(void)
{
    net_cfg_t cfg;
    net_settings(&cfg);
    apply_timezone(&cfg);

    s_ready_bits = xEventGroupCreate();
    ESP_RETURN_ON_FALSE(s_ready_bits, ESP_ERR_NO_MEM, TAG, "event group");
    ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "netif init");
    ESP_RETURN_ON_ERROR(esp_event_loop_create_default(), TAG, "event loop");
    s_netif = esp_netif_create_default_wifi_sta();
    ESP_RETURN_ON_FALSE(s_netif, ESP_FAIL, TAG, "create sta netif");

    const esp_timer_create_args_t targs = { .callback = reconnect_cb, .name = "wifi_reconnect" };
    ESP_RETURN_ON_ERROR(esp_timer_create(&targs, &s_reconnect_timer), TAG, "timer");

    ESP_RETURN_ON_ERROR(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event_handler, NULL), TAG, "");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event_handler, NULL), TAG, "");

    ESP_RETURN_ON_ERROR(settings_add_listener("wifi.", on_setting_changed, NULL), TAG, "listener");
    ESP_RETURN_ON_ERROR(settings_add_listener("time.", on_setting_changed, NULL), TAG, "listener");

    ESP_RETURN_ON_FALSE(xTaskCreate(sntp_task, "sntp", 5120, NULL, 3, &s_sntp_task) == pdPASS, ESP_ERR_NO_MEM, TAG,
                        "sntp task");
    ESP_RETURN_ON_FALSE(xTaskCreate(worker_task, "net_worker", 4096, NULL, 3, &s_worker) == pdPASS, ESP_ERR_NO_MEM,
                        TAG, "worker task");

    /* This brings up the SDIO link to the C6 and fails if the C6 does not answer. */
    const wifi_init_config_t init_cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_wifi_init(&init_cfg), TAG, "Wi-Fi init (is the C6 reachable?)");
    s_status.started = true;
    log_coprocessor_version();

    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_STA), TAG, "set mode");
    ESP_RETURN_ON_ERROR(configure_sta(&cfg), TAG, "set config");
    ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "Wi-Fi start");
    return ESP_OK;
}

void net_apply_time_settings(void)
{
    /* Timezone and NTP server only: must not touch the Wi-Fi link. */
    net_cfg_t cfg;
    net_settings(&cfg);
    apply_timezone(&cfg);
    sntp_kick();
}

void net_apply_wifi_settings(void)
{
    if (!s_status.started) {
        return;
    }
    net_cfg_t cfg;
    net_settings(&cfg);
    esp_timer_stop(s_reconnect_timer);
    s_backoff_ms = RECONNECT_MIN_MS;
    esp_wifi_disconnect();   /* reason 8 (ASSOC_LEAVE) is expected here */
    configure_sta(&cfg);
    if (cfg.wifi_ssid[0]) {
        schedule_reconnect();
    }
}

/*
 * Requests to the C6 go one at a time over SDIO and can wait seconds for an answer (on the
 * pre-flashed C6 firmware each one also waits behind a FeatureControl request that times
 * out every 5 s). So nothing the UI calls asks the C6: this task applies changed Wi-Fi
 * settings and keeps the signal strength for net_get_status(). After a few unanswered
 * strength requests it stops asking until the next connect; a scan fills it in too.
 */
#define RSSI_POLL_MS    30000
#define RSSI_MAX_FAILS  3


static void worker_task(void *arg)
{
    (void)arg;
    for (;;) {
        if (s_apply_pending) {
            s_apply_pending = false;
            net_apply_wifi_settings();
        }
        wifi_ap_record_t ap;
        if (s_status.connected && !s_scanning && s_rssi_fails < RSSI_MAX_FAILS) {
            if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
                s_rssi = ap.rssi;
                s_rssi_fails = 0;
            } else if (++s_rssi_fails == RSSI_MAX_FAILS) {
                ESP_LOGW(TAG, "The C6 does not report the signal strength; it is read from scans only");
            }
        }
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(RSSI_POLL_MS));
    }
}

void net_get_status(net_status_t *out)
{
    *out = s_status;
    net_cfg_t cfg;
    net_settings(&cfg);
    strlcpy(out->ssid, cfg.wifi_ssid, sizeof(out->ssid));
    out->rssi = s_status.connected ? s_rssi : 0;
}

bool net_is_connected(void)
{
    return s_status.connected;
}

static int ap_cmp(const void *a, const void *b)
{
    return ((const net_ap_t *)b)->rssi - ((const net_ap_t *)a)->rssi;
}

esp_err_t net_scan(net_ap_t *out, size_t max, size_t *count)
{
    *count = 0;
    if (!s_status.started) {
        return ESP_ERR_INVALID_STATE;
    }
    /* A connection attempt in progress makes the scan fail, so stop trying while it runs. */
    const bool was_connected = s_status.connected;
    s_scanning = true;
    if (!was_connected) {
        esp_timer_stop(s_reconnect_timer);
        esp_wifi_disconnect();
    }
    const wifi_scan_config_t sc = { .show_hidden = false };
    esp_err_t err = esp_wifi_scan_start(&sc, true);
    uint16_t n = 0;
    wifi_ap_record_t *recs = NULL;
    if (err == ESP_OK) {
        esp_wifi_scan_get_ap_num(&n);
        recs = calloc(n ? n : 1, sizeof(*recs));
        if (!recs) {
            err = ESP_ERR_NO_MEM;
            esp_wifi_clear_ap_list();
        } else {
            err = esp_wifi_scan_get_ap_records(&n, recs);
        }
    }
    s_scanning = false;
    if (!was_connected) {
        net_cfg_t cfg;
        net_settings(&cfg);
        if (cfg.wifi_ssid[0]) {
            s_backoff_ms = RECONNECT_MIN_MS;
            schedule_reconnect();
        }
    }
    if (err != ESP_OK) {
        free(recs);
        ESP_LOGW(TAG, "Scan failed: %s", esp_err_to_name(err));
        return err;
    }

    /* Each name once, with its strongest signal. */
    for (uint16_t i = 0; i < n; i++) {
        const char *ssid = (const char *)recs[i].ssid;
        if (!ssid[0]) {
            continue;
        }
        size_t j = 0;
        while (j < *count && strcmp(out[j].ssid, ssid) != 0) {
            j++;
        }
        if (j == *count) {
            if (*count == max) {
                continue;
            }
            strlcpy(out[j].ssid, ssid, sizeof(out[j].ssid));
            out[j].rssi = INT8_MIN;
            (*count)++;
        }
        if (recs[i].rssi > out[j].rssi) {
            out[j].rssi = recs[i].rssi;
            out[j].secure = recs[i].authmode != WIFI_AUTH_OPEN && recs[i].authmode != WIFI_AUTH_OWE;
        }
    }
    free(recs);
    qsort(out, *count, sizeof(*out), ap_cmp);
    if (was_connected) {
        net_cfg_t cfg;
        net_settings(&cfg);
        for (size_t j = 0; j < *count; j++) {
            if (strcmp(out[j].ssid, cfg.wifi_ssid) == 0) {
                s_rssi = out[j].rssi;
            }
        }
    }
    ESP_LOGI(TAG, "Scan: %u networks", (unsigned)*count);
    return ESP_OK;
}

esp_err_t net_wait_ready(uint32_t timeout_ms)
{
    if (!s_ready_bits) {
        return ESP_ERR_INVALID_STATE;
    }
    const TickType_t ticks = timeout_ms == UINT32_MAX ? portMAX_DELAY : pdMS_TO_TICKS(timeout_ms);
    const EventBits_t want = BIT_CONNECTED | BIT_TIME_SYNCED;
    const EventBits_t got = xEventGroupWaitBits(s_ready_bits, want, pdFALSE, pdTRUE, ticks);
    return (got & want) == want ? ESP_OK : ESP_ERR_TIMEOUT;
}
