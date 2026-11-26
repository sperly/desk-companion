#include "esp_log.h"

#include "audio.h"
#include "board.h"
#include "console.h"
#include "mail.h"
#include "net.h"
#include "news.h"
#include "sdcard.h"
#include "settings.h"
#include "spotify.h"
#include "ui_bridge.h"
#include "weather.h"

static const char *TAG = "desk";

static void on_display_setting(const char *key, void *ctx)
{
    if (board_has_display()) {
        settings_t cfg;
        settings_get(&cfg);
        board_backlight_set(cfg.brightness);
    }
}

void app_main(void)
{
    ESP_ERROR_CHECK(settings_init());
    ESP_ERROR_CHECK(settings_add_listener("display.", on_display_setting, NULL));
    ESP_ERROR_CHECK(board_init());   /* a missing display is not an error */

    /* uSD card for the album art cache. Without a card the rest keeps running. */
    esp_err_t err = sdcard_mount();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "No uSD card (%s); insert one and run 'sd mount'", esp_err_to_name(err));
    }

    /* Optional peripherals and data modules: failures are logged and the rest keeps running. */
    err = audio_init(board_i2c_bus());
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Audio unavailable: %s", esp_err_to_name(err));
    }

    err = net_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Network unavailable: %s", esp_err_to_name(err));
    }

    /* The data modules run headless; the UI only subscribes to their events. */
    if (weather_init() != ESP_OK) {
        ESP_LOGE(TAG, "Weather module failed to start");
    }
    if (news_init() != ESP_OK) {
        ESP_LOGE(TAG, "News module failed to start");
    }
    if (mail_init() != ESP_OK) {
        ESP_LOGE(TAG, "Mail module failed to start");
    }
    if (spotify_init() != ESP_OK) {
        ESP_LOGE(TAG, "Spotify module failed to start");
    }

    if (board_has_display()) {
        settings_t cfg;
        settings_get(&cfg);
        ui_bridge_start();
        /* Backlight on only after the first frame is ready. */
        board_backlight_set(cfg.brightness);
    } else {
        ESP_LOGW(TAG, "Running headless");
    }

    desk_console_start();
}
