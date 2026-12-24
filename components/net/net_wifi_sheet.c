/*
 * Settings > Wi-Fi: the networks the radio can hear, strongest first. Tap one, type its
 * password on the on-screen keyboard and Connect; the settings wifi.ssid and wifi.pass
 * are saved and the device reconnects (net.c listens to them).
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "net.h"
#include "settings.h"
#include "ui_widget.h"

#define SCAN_MAX     20
#define LIST_W       776
#define RIGHT_X      820
#define RIGHT_W      (1920 - RIGHT_X - UI_SHEET_MARGIN)
#define MSG_SHOW_MS  6000
#define PASS_MIN     8              /* WPA2/WPA3 passwords are 8-63 characters */

static void sheet_open(void);

/* ================================================================ Status == */

static const char *signal_word(int rssi)
{
    return rssi >= -60 ? "strong" : rssi >= -70 ? "good" : "weak";
}

static void status_text(char *out, size_t n)
{
    net_status_t st;
    net_get_status(&st);
    if (!st.started) {
        snprintf(out, n, "Wi-Fi is not available: the radio chip does not answer.");
    } else if (!st.ssid[0]) {
        snprintf(out, n, "No network chosen.");
    } else if (st.connected) {
        if (st.rssi) {
            snprintf(out, n, "Connected to %s, %s, signal %s.", st.ssid, st.ip, signal_word(st.rssi));
        } else {
            snprintf(out, n, "Connected to %s, %s.", st.ssid, st.ip);   /* strength not known yet */
        }
    } else {
        snprintf(out, n, "Connecting to %s...", st.ssid);
    }
}

/* ========================================================= Settings card == */

static bool page_summary(char *value, size_t n)
{
    net_status_t st;
    net_get_status(&st);
    snprintf(value, n, "%s", st.ssid[0] ? st.ssid : "Not set");
    return st.ssid[0] != '\0';
}

static void page_status(char *out, size_t n)
{
    net_status_t st;
    net_get_status(&st);
    if (!st.started) {
        snprintf(out, n, "Not available");
    } else if (st.connected) {
        snprintf(out, n, st.rssi ? "Connected, signal %s" : "Connected", signal_word(st.rssi));
    } else {
        snprintf(out, n, "%s", st.ssid[0] ? "Not connected" : "");
    }
}

static const ui_settings_page_t s_page = {
    .group = "net",
    .title = "WI-FI",
    .summary = page_summary,
    .status = page_status,
    .button = "Change network",
    .button_new = "Choose network",
    .open = sheet_open,
    .order = 10,
};
UI_SETTINGS_PAGE_REGISTER("wifi", s_page)

/* ================================================================= Sheet == */

static lv_obj_t *s_sheet, *s_state, *s_list;
static lv_obj_t *s_hint, *s_pick_title, *s_ta, *s_kb, *s_connect;
static net_ap_t s_aps[SCAN_MAX];
static size_t s_ap_n;
static net_ap_t s_pick;
static bool s_picked, s_scanning;
static uint32_t s_msg_until;

static void msg(const char *text)
{
    lv_label_set_text(s_state, text);
    s_msg_until = lv_tick_get() + MSG_SHOW_MS;
}

static void state_refresh(void)
{
    if (s_msg_until && (int32_t)(lv_tick_get() - s_msg_until) < 0) {
        return;                                     /* an action's message is showing */
    }
    s_msg_until = 0;
    char t[128];
    status_text(t, sizeof(t));
    lv_label_set_text(s_state, t);
}

static void timer_cb(lv_timer_t *t)
{
    (void)t;
    if (s_sheet && !lv_obj_is_hidden(s_sheet)) {
        state_refresh();
    }
}

/* The right side: a hint, or the chosen network with its password and the keyboard. */
static void right_show(void)
{
    const bool pass = s_picked && s_pick.secure;
    lv_obj_set_hidden(s_hint, s_picked);
    lv_obj_set_hidden(s_pick_title, !s_picked);
    lv_obj_set_hidden(s_ta, !pass);
    lv_obj_set_hidden(s_kb, !pass);
    lv_obj_set_hidden(s_connect, !s_picked || pass);
    if (!s_picked) {
        return;
    }
    char t[NET_SSID_MAX + 32];
    snprintf(t, sizeof(t), "%s %s", pass ? "PASSWORD FOR" : "OPEN NETWORK", s_pick.ssid);
    lv_label_set_text(s_pick_title, t);
    if (pass) {
        net_cfg_t cfg;
        net_settings(&cfg);
        const bool saved = strcmp(cfg.wifi_ssid, s_pick.ssid) == 0 && cfg.wifi_pass[0];
        lv_textarea_set_text(s_ta, "");
        lv_textarea_set_placeholder_text(s_ta, saved ? "Saved. Type a new one to replace it." : "Password");
        lv_obj_add_state(s_ta, LV_STATE_FOCUSED);
        ui_keyboard_set_target(s_kb, s_ta);
    }
}

static void pick_cb(lv_event_t *e)
{
    const size_t i = (size_t)(intptr_t)lv_event_get_user_data(e);
    if (i < s_ap_n) {
        s_pick = s_aps[i];
        s_picked = true;
        right_show();
    }
}

static void list_note(const char *text)
{
    lv_obj_clean(s_list);
    lv_obj_t *l = ui_label(s_list, &g_st.text_muted, text);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(l, lv_pct(100));
}

/* With the LVGL lock held. */
static void show_list(esp_err_t err, const net_ap_t *aps, size_t n)
{
    s_ap_n = 0;
    if (err == ESP_ERR_INVALID_STATE) {
        list_note("Wi-Fi is not available: the radio chip does not answer.");
        return;
    }
    if (err != ESP_OK) {
        list_note("The scan failed. Tap Scan to try again.");
        return;
    }
    if (n == 0) {
        list_note("No networks found. Tap Scan to look again.");
        return;
    }
    lv_obj_clean(s_list);
    memcpy(s_aps, aps, n * sizeof(s_aps[0]));
    s_ap_n = n;

    net_status_t st;
    net_get_status(&st);
    for (size_t i = 0; i < n; i++) {
        lv_obj_t *b = ui_button(s_list, lv_pct(100), 56, &g_st.btn);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_hor(b, 20, 0);
        lv_obj_set_style_pad_column(b, 16, 0);
        ui_label_fill(b, &g_st.text_strong, s_aps[i].ssid);
        char d[48];
        const bool here = st.connected && strcmp(st.ssid, s_aps[i].ssid) == 0;
        snprintf(d, sizeof(d), "%s%s, %s", here ? "Connected, " : "", s_aps[i].secure ? "secured" : "open",
                 signal_word(s_aps[i].rssi));
        ui_label(b, &g_st.small_muted, d);
        lv_obj_add_event_cb(b, pick_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
}

static void scan_task(void *arg)
{
    (void)arg;
    net_ap_t *aps = calloc(SCAN_MAX, sizeof(*aps));
    size_t n = 0;
    const esp_err_t err = aps ? net_scan(aps, SCAN_MAX, &n) : ESP_ERR_NO_MEM;
    if (ui_lock()) {
        show_list(err, aps, n);
        s_scanning = false;
        ui_unlock();
    }
    free(aps);
    vTaskDelete(NULL);
}

static void start_scan(void)
{
    if (s_scanning) {
        return;
    }
    list_note("Looking for networks...");
    if (xTaskCreate(scan_task, "wifi_scan", 6144, NULL, 2, NULL) != pdPASS) {
        show_list(ESP_ERR_NO_MEM, NULL, 0);
        return;
    }
    s_scanning = true;
}

static void scan_cb(lv_event_t *e)
{
    (void)e;
    start_scan();
}

static void connect(void *ctx)
{
    (void)ctx;
    if (!s_picked) {
        return;
    }
    if (s_pick.secure) {
        const char *pw = lv_textarea_get_text(s_ta);
        net_cfg_t cfg;
        net_settings(&cfg);
        const bool keep = !pw[0] && strcmp(cfg.wifi_ssid, s_pick.ssid) == 0 && cfg.wifi_pass[0];
        if (!keep) {
            if (strlen(pw) < PASS_MIN) {
                msg("A Wi-Fi password has at least 8 characters.");
                return;
            }
            if (settings_set_value("wifi.pass", pw) != ESP_OK) {
                msg("That password is not accepted (at most 64 characters).");
                return;
            }
        }
    } else if (settings_set_value("wifi.pass", "") != ESP_OK) {
        msg("Could not save the network.");
        return;
    }
    if (settings_set_value("wifi.ssid", s_pick.ssid) != ESP_OK) {
        msg("Could not save the network.");
        return;
    }
    char t[NET_SSID_MAX + 32];
    snprintf(t, sizeof(t), "Saved. Connecting to %s...", s_pick.ssid);
    msg(t);
    lv_textarea_set_text(s_ta, "");
    s_picked = false;
    right_show();
}

static void connect_cb(lv_event_t *e)
{
    (void)e;
    connect(NULL);
}

static void build_sheet(void)
{
    const int32_t m = UI_SHEET_MARGIN;
    s_sheet = ui_sheet_create("WI-FI");

    s_state = ui_label(s_sheet, &g_st.text, "");
    lv_label_set_long_mode(s_state, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(s_state, m, 104);
    lv_obj_set_width(s_state, LIST_W - 180);

    lv_obj_t *scan = ui_button(s_sheet, 150, 56, &g_st.btn);
    lv_obj_set_pos(scan, m + LIST_W - 150, 92);
    ui_label(scan, &g_st.text_strong, "Scan");
    lv_obj_add_event_cb(scan, scan_cb, LV_EVENT_CLICKED, NULL);

    s_list = ui_box(s_sheet);
    lv_obj_set_scrollable(s_list, true);
    lv_obj_set_clickable(s_list, true);
    lv_obj_set_scrollbar_mode(s_list, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_add_style(s_list, &g_st.divider, LV_PART_SCROLLBAR);
    lv_obj_set_pos(s_list, m, 164);
    lv_obj_set_size(s_list, LIST_W, 480 - 164 - m);
    lv_obj_set_flex_flow(s_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_gap(s_list, 8, 0);

    s_hint = ui_label(s_sheet, &g_st.text_muted, "Tap a network to connect to it. Networks that hide their "
                      "name are not listed: set those with the console command wifi <name> <password>.");
    lv_label_set_long_mode(s_hint, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(s_hint, RIGHT_X, 104);
    lv_obj_set_width(s_hint, 700);

    s_pick_title = ui_one_line(s_sheet, &g_st.heading, "");
    lv_obj_set_pos(s_pick_title, RIGHT_X, m);
    lv_obj_set_width(s_pick_title, RIGHT_W);

    s_ta = ui_text_field(s_sheet);
    lv_obj_set_pos(s_ta, RIGHT_X, 64);
    lv_obj_set_size(s_ta, RIGHT_W, 64);
    lv_textarea_set_max_length(s_ta, NET_PASS_MAX - 1);

    s_kb = ui_keyboard_create(s_sheet, "Connect", connect, NULL);
    lv_obj_set_pos(s_kb, RIGHT_X, 144);
    lv_obj_set_size(s_kb, RIGHT_W, 480 - 144 - m);

    s_connect = ui_button(s_sheet, 220, 64, &g_st.btn_primary);
    lv_obj_set_pos(s_connect, RIGHT_X, 72);
    ui_label(s_connect, &g_st.badge_text, "Connect");
    lv_obj_add_event_cb(s_connect, connect_cb, LV_EVENT_CLICKED, NULL);

    lv_timer_create(timer_cb, 1000, NULL);
}

static void sheet_open(void)
{
    if (!s_sheet) {
        build_sheet();
    }
    s_picked = false;
    s_msg_until = 0;
    right_show();
    state_refresh();
    ui_sheet_open(s_sheet);
    start_scan();
}

/* For the simulator's screenshots: the list from a scan, and a network picked. */
void net_wifi_sheet_preview(void)
{
    if (!s_sheet) {
        return;
    }
    net_ap_t aps[SCAN_MAX];
    size_t n = 0;
    const esp_err_t err = net_scan(aps, SCAN_MAX, &n);
    show_list(err, aps, n);
    if (s_ap_n > 1) {
        s_pick = s_aps[1];
        s_picked = true;
        right_show();
        lv_textarea_set_text(s_ta, "Correct-Horse");
    }
}
