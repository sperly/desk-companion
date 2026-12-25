/*
 * Glue between the device and the UI: the LVGL lock, settings listeners that apply the
 * theme, its background image and the dashboard layout, the Wi-Fi indicator and the
 * DESK.CFG import button.
 * Widgets bring their own data to their cards (ui_widget.h), so nothing here knows them.
 */

#include "ui_bridge.h"

#include <stdio.h>
#include <string.h>

#include "backgrounds.h"
#include "board.h"
#include "core_settings.h"
#include "esp_log.h"
#include "lvgl.h"
#include "schedule_sheet.h"
#include "net.h"
#include "sd_config.h"
#include "sdcard.h"
#include "settings.h"
#include "ui.h"

static const char *TAG = "ui_bridge";

/* ---- settings -> UI ---- */

static void on_ui_setting(const char *key, void *ctx)
{
    core_cfg_t cfg;
    core_settings(&cfg);
    if (!board_lvgl_lock(1000)) {
        return;
    }
    if (strcmp(key, "ui.layout") == 0) {
        /* Also called after the UI saved its own change; the UI then finds nothing to do. */
        ui_set_layout(cfg.layout);
        char now[CORE_LAYOUT_MAX];
        ui_get_layout(now, sizeof(now));
        board_lvgl_unlock();
        ESP_LOGI(TAG, "layout: %s", now);
    } else if (strcmp(key, "ui.theme") == 0) {
        ui_set_theme(cfg.theme);
        board_lvgl_unlock();
        ESP_LOGI(TAG, "theme: %s", ui_theme_name(ui_get_theme()));
    } else if (strcmp(key, "ui.backgrounds") == 0) {
        ui_background_reload();
        board_lvgl_unlock();
    } else if (strncmp(key, "ui.aurora.", 10) == 0) {
        ui_aurora_reload();
        board_lvgl_unlock();
    } else {
        board_lvgl_unlock();
    }
}

/* ---- host services for the UI ---- */

static bool host_lock(void)
{
    return board_lvgl_lock(1000);
}

static void host_unlock(void)
{
    board_lvgl_unlock();
}

static void host_import_sd_config(char *msg, size_t msg_size)
{
    if (!sdcard_mounted() && sdcard_mount() != ESP_OK) {
        snprintf(msg, msg_size, "No uSD card found. Insert it and try again.");
        return;
    }
    int applied = 0, failed = 0;
    const esp_err_t err = sd_config_import(&applied, &failed);
    if (err == ESP_ERR_NOT_FOUND) {
        snprintf(msg, msg_size, "No DESK.CFG on the uSD card.");
    } else if (err != ESP_OK) {
        snprintf(msg, msg_size, "Import failed: %s", esp_err_to_name(err));
    } else if (failed) {
        snprintf(msg, msg_size, "Imported %d, %d lines failed (see DESK.ERR on the card).", applied, failed);
    } else {
        snprintf(msg, msg_size, "Imported %d setting%s. DESK.CFG was removed from the card.", applied,
                 applied == 1 ? "" : "s");
    }
}

static const ui_host_t s_host = {
    .lock = host_lock,
    .unlock = host_unlock,
    .import_sd_config = host_import_sd_config,
    .bg_list = backgrounds_list,
    .bg_load = backgrounds_load,
    .slide = board_slide,
    .slide_layer = board_slide_layer,
    .slide_layers = board_slide_layers,
};

/* ---- Wi-Fi indicator, polled; runs inside the LVGL task ---- */

static void status_timer_cb(lv_timer_t *t)
{
    net_status_t st;
    net_get_status(&st);
    ui_update_status(st.connected, st.ssid);
}

void ui_bridge_start(void)
{
    if (!board_has_display()) {
        return;
    }
    core_cfg_t cfg;
    core_settings(&cfg);
    if (!board_lvgl_lock(-1)) {
        return;
    }
    ui_set_host(&s_host);
    schedule_sheet_register();
    ui_init(cfg.theme);             /* each card shows what its service has so far */
    lv_timer_create(status_timer_cb, 2000, NULL);
    status_timer_cb(NULL);
    board_lvgl_unlock();

    settings_add_listener("ui.", on_ui_setting, NULL);
    ESP_LOGI(TAG, "UI running, theme %s, %d widgets", ui_theme_name(ui_get_theme()), ui_widget_n());
}
