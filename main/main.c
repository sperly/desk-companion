#include <stdlib.h>

#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_log.h"

#include "audio.h"
#include "board.h"
#include "console.h"
#include "core_settings.h"
#include "net.h"
#include "location.h"
#include "sd_config.h"
#include "sdcard.h"
#include "settings.h"
#include "ui_bridge.h"
#include "ui_widget.h"

static const char *TAG = "desk";

static void on_display_setting(const char *key, void *ctx)
{
    if (board_has_display()) {
        core_cfg_t cfg;
        core_settings(&cfg);
        board_backlight_set(cfg.brightness);
    }
}

/*
 * cJSON in PSRAM. A parsed response is thousands of small nodes (Spotify's queue alone is
 * 100 KB of JSON), and small allocations go to internal RAM first, where they used up the
 * DMA-capable RAM that ESP-Hosted takes its Wi-Fi frame buffers from: frames were dropped and
 * connections timed out.
 */
static void *json_malloc(size_t size)
{
    void *p = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : malloc(size);
}

void app_main(void)
{
    cJSON_InitHooks(&(cJSON_Hooks){ .malloc_fn = json_malloc, .free_fn = free });
    /* Every settings group (core, network, the widgets built in) registered itself before this. */
    ESP_ERROR_CHECK(settings_init());
    ESP_ERROR_CHECK(settings_add_listener("display.", on_display_setting, NULL));
    ESP_ERROR_CHECK(board_init());   /* a missing display is not an error */

    /* uSD card for the album art cache. Without a card the rest keeps running. */
    esp_err_t err = sdcard_mount();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "No uSD card (%s); insert one and run 'sd mount'", esp_err_to_name(err));
    } else {
        /* One-time import of DESK.CFG (e.g. Spotify credentials) before the widgets start. */
        sd_config_import(NULL, NULL);
    }

    /* Optional peripherals and the widgets' services: failures are logged and the rest keeps running. */
    err = audio_init(board_i2c_bus());
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Audio unavailable: %s", esp_err_to_name(err));
    }

    err = net_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Network unavailable: %s", esp_err_to_name(err));
    }

    /* Data services run headless too; the cards show their data once the UI exists. */
    location_start();
    ui_widgets_start();

    if (board_has_display()) {
        core_cfg_t cfg;
        core_settings(&cfg);
        ui_bridge_start();
        /* Backlight on only after the first frame is ready. */
        board_backlight_set(cfg.brightness);
    } else {
        ESP_LOGW(TAG, "Running headless");
    }

    desk_console_start();
}
