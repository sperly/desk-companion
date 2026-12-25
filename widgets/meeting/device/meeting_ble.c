/*
 * The meeting widget's link to the PC: the GATT server of the meeting-indicator lamp, so
 * the service on the PC connects to this display as it does to the lamp. Nordic-style UART
 * over BLE with the lamp's UUIDs (the same as src/device/ble.rs in the service):
 *
 *   service 8f3c0001-6b2a-4c1e-9d55-0a1b2c3d4e5f
 *   RX      8f3c0002-...  PC -> display, write, needs an encrypted link
 *   TX      8f3c0003-...  display -> PC, notify
 *
 * The NimBLE host runs on the P4. The controller is on the ESP32-C6, reached through
 * ESP-Hosted (HCI over the same SDIO link as Wi-Fi). Pairing is Just Works with bonding,
 * as on the lamp; bonds are kept in NVS (CONFIG_BT_NIMBLE_NVS_PERSIST), and a PC that lost
 * its bond may pair again.
 *
 * Without the Bluetooth options of sdkconfig.defaults, the file builds a stand-in that
 * reports "unavailable", so the widget still builds and runs.
 */

#include "sdkconfig.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "../meeting.h"

static const char *TAG = "meeting_ble";

#if CONFIG_BT_NIMBLE_ENABLED && CONFIG_ESP_HOSTED_HOST_FEAT_BT

#include "esp_hosted_bt_host_stack.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "store/config/ble_store_config.h"

/* The bond store in NVS. NimBLE has no header that declares it. */
void ble_store_config_init(void);

#define ATT_PAYLOAD     20          /* default MTU 23 less the ATT header; lines are shorter */
#define RETRY_MS        60000

/* Connection timing asked of the PC. BlueZ starts with a 420 ms supervision timeout, shorter
 * than the gaps the C6 can leave while its one radio serves Wi-Fi, so the link drops with
 * HCI 0x08. Linux rejects an interval outside its own range (30-50 ms by default). */
/* Advertising every 0.55-0.76 s, not the stack's default 30-60 ms: the C6 has one radio for
 * Wi-Fi and Bluetooth, and fast advertising held Wi-Fi up for seconds at a time (the first
 * HTTPS requests after boot timed out). The PC still finds and reconnects within a second. */
#define ADV_ITVL_MIN    874         /* 546.25 ms, in 0.625 ms units */
#define ADV_ITVL_MAX    1216        /* 760 ms */
#define CONN_ITVL_MIN   24          /* 30 ms, in 1.25 ms units */
#define CONN_ITVL_MAX   40          /* 50 ms */
#define CONN_TIMEOUT    600         /* 6 s, in 10 ms units */

/* Byte order is little endian: the UUID as written above, reversed. */
static const ble_uuid128_t s_svc_uuid = BLE_UUID128_INIT(0x5f, 0x4e, 0x3d, 0x2c, 0x1b, 0x0a, 0x55, 0x9d,
                                                         0x1e, 0x4c, 0x2a, 0x6b, 0x01, 0x00, 0x3c, 0x8f);
static const ble_uuid128_t s_rx_uuid = BLE_UUID128_INIT(0x5f, 0x4e, 0x3d, 0x2c, 0x1b, 0x0a, 0x55, 0x9d,
                                                        0x1e, 0x4c, 0x2a, 0x6b, 0x02, 0x00, 0x3c, 0x8f);
static const ble_uuid128_t s_tx_uuid = BLE_UUID128_INIT(0x5f, 0x4e, 0x3d, 0x2c, 0x1b, 0x0a, 0x55, 0x9d,
                                                        0x1e, 0x4c, 0x2a, 0x6b, 0x03, 0x00, 0x3c, 0x8f);

static TaskHandle_t s_task;
static uint16_t s_tx_handle;
static volatile uint16_t s_conn = BLE_HS_CONN_HANDLE_NONE;
static volatile bool s_notify;          /* the PC subscribed to TX */
static volatile bool s_synced;          /* NimBLE and the controller are ready */
static uint8_t s_own_addr_type;
static bool s_hosted_up, s_host_up;     /* the HCI binding, and NimBLE with its GATT server */
static bool s_nimble_failed;            /* NimBLE was initialised but the server did not come up */

/* ================================================================== GATT == */

/* Lines arrive in 20 byte writes; the line ends at a newline, as on the lamp. */
static void rx_feed(const uint8_t *data, size_t len)
{
    static char line[MEETING_RX_MAX];
    static size_t used;
    static bool drop;
    for (size_t i = 0; i < len; i++) {
        const char c = (char)data[i];
        if (c == '\r') {
            continue;
        }
        if (c == '\n') {
            if (!drop && used > 0) {
                line[used] = '\0';
                meeting_link_rx(line);
            }
            used = 0;
            drop = false;
        } else if (!drop) {
            if (used + 1 < sizeof(line)) {
                line[used++] = c;
            } else {
                used = 0;               /* too long to be ours: skip to the next line */
                drop = true;
            }
        }
    }
}

static int rx_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) {
        return BLE_ATT_ERR_UNLIKELY;
    }
    uint8_t buf[256];
    uint16_t len = 0;
    if (OS_MBUF_PKTLEN(ctxt->om) > sizeof(buf)) {
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }
    if (ble_hs_mbuf_to_flat(ctxt->om, buf, sizeof(buf), &len) != 0) {
        return BLE_ATT_ERR_UNLIKELY;
    }
    rx_feed(buf, len);
    return 0;
}

static int tx_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    return BLE_ATT_ERR_READ_NOT_PERMITTED;      /* notify only */
}

static const struct ble_gatt_svc_def s_services[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &s_svc_uuid.u,
        .characteristics = (struct ble_gatt_chr_def[]) {
            {
                .uuid = &s_rx_uuid.u,
                .access_cb = rx_access,
                .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_ENC,
            },
            {
                .uuid = &s_tx_uuid.u,
                .access_cb = tx_access,
                .val_handle = &s_tx_handle,
                .flags = BLE_GATT_CHR_F_NOTIFY,
            },
            { 0 },
        },
    },
    { 0 },
};

void meeting_link_send(const char *line)
{
    if (s_conn == BLE_HS_CONN_HANDLE_NONE || !s_notify) {
        return;
    }
    char buf[MEETING_LINE_MAX + 2];
    const int n = snprintf(buf, sizeof(buf), "%s\n", line);
    if (n <= 0 || (size_t)n >= sizeof(buf)) {
        return;
    }
    for (int sent = 0; sent < n; sent += ATT_PAYLOAD) {
        struct os_mbuf *om = ble_hs_mbuf_from_flat(buf + sent, n - sent > ATT_PAYLOAD ? ATT_PAYLOAD : n - sent);
        if (!om || ble_gatts_notify_custom(s_conn, s_tx_handle, om) != 0) {
            ESP_LOGW(TAG, "could not send \"%s\"", line);
            return;
        }
    }
}

/* ============================================================== Advertising == */

static int gap_event(struct ble_gap_event *event, void *arg);

/* Start advertising under the current name, or stop when Bluetooth is switched off. */
static void adv_apply(void)
{
    if (!s_synced) {
        return;
    }
    meeting_cfg_t cfg;
    meeting_settings(&cfg);

    if (!cfg.ble) {
        if (s_conn != BLE_HS_CONN_HANDLE_NONE) {
            ble_gap_terminate(s_conn, BLE_ERR_REM_USER_CONN_TERM);      /* adv restarts on the event */
        } else {
            ble_gap_adv_stop();
            meeting_link_set(MEETING_LINK_DISABLED, "");
        }
        return;
    }
    if (s_conn != BLE_HS_CONN_HANDLE_NONE) {
        return;                         /* a new name applies at the next disconnect */
    }
    if (ble_gap_adv_active()) {
        ble_gap_adv_stop();
    }

    ble_svc_gap_device_name_set(cfg.name);
    /* The PC scans for the service and then checks the name: UUID in the advertisement, name in the response. */
    struct ble_hs_adv_fields fields = { 0 };
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.uuids128 = (ble_uuid128_t *)&s_svc_uuid;
    fields.num_uuids128 = 1;
    fields.uuids128_is_complete = 1;
    struct ble_hs_adv_fields rsp = { 0 };
    rsp.name = (uint8_t *)cfg.name;
    rsp.name_len = (uint8_t)strlen(cfg.name);
    rsp.name_is_complete = 1;

    int rc = ble_gap_adv_set_fields(&fields);
    if (rc == 0) {
        rc = ble_gap_adv_rsp_set_fields(&rsp);
    }
    if (rc == 0) {
        const struct ble_gap_adv_params params = { .conn_mode = BLE_GAP_CONN_MODE_UND,
                                                   .disc_mode = BLE_GAP_DISC_MODE_GEN,
                                                   .itvl_min = ADV_ITVL_MIN,
                                                   .itvl_max = ADV_ITVL_MAX };
        rc = ble_gap_adv_start(s_own_addr_type, NULL, BLE_HS_FOREVER, &params, gap_event, NULL);
    }
    if (rc != 0) {
        ESP_LOGE(TAG, "advertising failed: %d", rc);
        meeting_link_set(MEETING_LINK_UNAVAILABLE, "Could not advertise.");
        return;
    }
    ESP_LOGI(TAG, "advertising as \"%s\"", cfg.name);
    meeting_link_set(MEETING_LINK_ADVERTISING, cfg.name);
}

static void log_timing(const char *what, uint16_t handle)
{
    struct ble_gap_conn_desc d;
    if (ble_gap_conn_find(handle, &d) == 0) {
        ESP_LOGI(TAG, "%s: interval %u ms, latency %u, supervision timeout %u ms", what,
                 d.conn_itvl * 5 / 4, d.conn_latency, d.supervision_timeout * 10);
    }
}

static void request_timing(uint16_t handle)
{
    const struct ble_gap_upd_params p = { .itvl_min = CONN_ITVL_MIN, .itvl_max = CONN_ITVL_MAX,
                                          .latency = 0, .supervision_timeout = CONN_TIMEOUT };
    const int rc = ble_gap_update_params(handle, &p);
    if (rc != 0) {
        ESP_LOGW(TAG, "connection update request failed: %d", rc);
    }
}

static void connected(uint16_t handle)
{
    s_conn = handle;
    s_notify = false;
    log_timing("PC connected", handle);
    meeting_link_set(MEETING_LINK_CONNECTED, "");
}

static int gap_event(struct ble_gap_event *event, void *arg)
{
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
#ifdef BLE_GAP_EVENT_LINK_ESTAB
    case BLE_GAP_EVENT_LINK_ESTAB:
#endif
        if (event->connect.status == 0) {
            connected(event->connect.conn_handle);
        } else {
            ESP_LOGW(TAG, "connect failed: %d", event->connect.status);
            adv_apply();
        }
        return 0;

    case BLE_GAP_EVENT_DISCONNECT:
        /* HCI reasons come as BLE_HS_ERR_HCI_BASE + code; 0x08 is a supervision timeout. */
        ESP_LOGI(TAG, "PC disconnected (reason %d, HCI 0x%02x)", event->disconnect.reason,
                 event->disconnect.reason - BLE_HS_ERR_HCI_BASE);
        s_conn = BLE_HS_CONN_HANDLE_NONE;
        s_notify = false;
        adv_apply();
        return 0;

    case BLE_GAP_EVENT_ADV_COMPLETE:
        adv_apply();
        return 0;

    case BLE_GAP_EVENT_SUBSCRIBE:
        if (event->subscribe.attr_handle == s_tx_handle) {
            s_notify = event->subscribe.cur_notify;
        }
        return 0;

    case BLE_GAP_EVENT_ENC_CHANGE:
        ESP_LOGI(TAG, "link %s", event->enc_change.status == 0 ? "encrypted" : "not encrypted");
        if (event->enc_change.status == 0) {
            request_timing(event->enc_change.conn_handle);  /* after pairing, not during it */
        }
        return 0;

    case BLE_GAP_EVENT_CONN_UPDATE:
        if (event->conn_update.status == 0) {
            log_timing("connection updated", event->conn_update.conn_handle);
        } else {
            ESP_LOGW(TAG, "connection update rejected: %d", event->conn_update.status);
        }
        return 0;

    case BLE_GAP_EVENT_REPEAT_PAIRING: {
        /* The PC pairs again, e.g. after the user removed us there: forget the old bond. */
        struct ble_gap_conn_desc desc;
        if (ble_gap_conn_find(event->repeat_pairing.conn_handle, &desc) == 0) {
            ble_store_util_delete_peer(&desc.peer_id_addr);
        }
        return BLE_GAP_REPEAT_PAIRING_RETRY;
    }

    default:
        return 0;
    }
}

/* ============================================================== The stack == */

static void on_sync(void)
{
    int rc = ble_hs_util_ensure_addr(0);
    if (rc == 0) {
        rc = ble_hs_id_infer_auto(0, &s_own_addr_type);
    }
    if (rc != 0) {
        ESP_LOGE(TAG, "no Bluetooth address: %d", rc);
        meeting_link_set(MEETING_LINK_UNAVAILABLE, "No Bluetooth address.");
        return;
    }
    s_synced = true;
    adv_apply();
}

static void on_reset(int reason)
{
    ESP_LOGW(TAG, "NimBLE reset (reason %d)", reason);
    s_synced = false;
    s_conn = BLE_HS_CONN_HANDLE_NONE;
    s_notify = false;
}

static void host_task(void *arg)
{
    nimble_port_run();
    nimble_port_freertos_deinit();
}

static void unavailable(const char *what, esp_err_t err)
{
    char why[MEETING_DETAIL_MAX];
    snprintf(why, sizeof(why), "%s: %s", what, esp_err_to_name(err));
    ESP_LOGE(TAG, "%s", why);
    meeting_link_set(MEETING_LINK_UNAVAILABLE, why);
}

/* The controller on the C6, then NimBLE with the lamp's GATT server. */
static bool stack_up(void)
{
    if (!s_hosted_up) {
        meeting_link_set(MEETING_LINK_STARTING, "");
        /* Needs ESP-Hosted 3.x firmware on the C6 (net.c logs its version), which starts its
         * controller when told to; 2.x never answers that request (update it with c6ota). */
        esp_hosted_bt_host_stack_cfg_t bt = ESP_HOSTED_BT_HOST_STACK_CONFIG_DEFAULT();
        const esp_err_t err = esp_hosted_bt_host_stack_setup(&bt);
        if (err != ESP_OK) {
            unavailable("C6 has no Bluetooth", err);
            return false;
        }
        s_hosted_up = true;
    }
    if (s_host_up) {
        return true;
    }
    if (s_nimble_failed) {
        return false;                   /* NimBLE cannot be initialised twice; the reason is on the card */
    }

    esp_err_t err = nimble_port_init();
    if (err != ESP_OK) {
        unavailable("NimBLE init", err);
        return false;
    }
    s_nimble_failed = true;             /* until the server is up */
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.reset_cb = on_reset;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    /* Just Works, bonding, LE Secure Connections: the lamp has no display or keys either. */
    ble_hs_cfg.sm_io_cap = BLE_HS_IO_NO_INPUT_OUTPUT;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_mitm = 0;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;

    ble_svc_gap_init();
    ble_svc_gatt_init();
    int rc = ble_gatts_count_cfg(s_services);
    if (rc == 0) {
        rc = ble_gatts_add_svcs(s_services);
    }
    if (rc != 0) {
        ESP_LOGE(TAG, "GATT server failed: %d", rc);
        meeting_link_set(MEETING_LINK_UNAVAILABLE, "Could not start the GATT server.");
        return false;
    }
    ble_store_config_init();
    s_nimble_failed = false;
    s_host_up = true;
    nimble_port_freertos_init(host_task);   /* on_sync follows once the controller answers */
    return true;
}

static void link_task(void *arg)
{
    bool failed = false;
    for (;;) {
        meeting_cfg_t cfg;
        meeting_settings(&cfg);
        if (cfg.ble && !s_host_up) {
            failed = !stack_up();
        } else if (!cfg.ble && !s_host_up) {
            meeting_link_set(MEETING_LINK_DISABLED, "");
        } else {
            adv_apply();
        }
        /* Woken by a settings change; after a failure, try again now and then. */
        ulTaskNotifyTake(pdTRUE, failed && cfg.ble ? pdMS_TO_TICKS(RETRY_MS) : portMAX_DELAY);
    }
}

esp_err_t meeting_link_start(void)
{
    if (xTaskCreate(link_task, "meeting_bt", 4096, NULL, 4, &s_task) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

void meeting_link_restart(void)
{
    if (s_task) {
        xTaskNotifyGive(s_task);
    }
}

#else /* no Bluetooth in the sdkconfig */

esp_err_t meeting_link_start(void)
{
    ESP_LOGW(TAG, "Bluetooth is not enabled in sdkconfig (see Bluetooth in sdkconfig.defaults; delete sdkconfig)");
    meeting_link_set(MEETING_LINK_UNAVAILABLE, "Bluetooth is off in sdkconfig.");
    return ESP_OK;
}

void meeting_link_restart(void)
{
}

void meeting_link_send(const char *line)
{
}

#endif
