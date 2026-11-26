/*
 * DeskCompanion simulator. Starts the same modules as main/main.c, but draws the
 * UI into an SDL window and takes the mouse as the touch screen.
 *
 *   mouse click  tap          drag left/right  swipe (change page)
 *   gear button  settings     "Change place"   place picker with keyboard
 */

#include <stdint.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

#include "audio.h"
#include "board.h"
#include "spotify.h"
#include "lvgl/drivers/sdl/lv_sdl_mouse.h"
#include "lvgl/drivers/sdl/lv_sdl_window.h"
#include "esp_err.h"
#include "esp_log.h"
#include "lvgl.h"
#include "mail.h"
#include "net.h"
#include "news.h"
#include "settings.h"
#include "ui_bridge.h"
#include "weather.h"

#define SCREEN_W 1920
#define SCREEN_H 480

static const char *TAG = "sim";

static uint32_t tick_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}

static void on_display_setting(const char *key, void *ctx)
{
    (void)key; (void)ctx;
    settings_t cfg;
    settings_get(&cfg);
    board_backlight_set(cfg.brightness);
}

int main(void)
{
    lv_init();
    lv_tick_set_cb(tick_ms);

    lv_display_t *disp = lv_sdl_window_create(SCREEN_W, SCREEN_H);
    lv_sdl_window_set_title(disp, "DeskCompanion simulator");
    lv_sdl_mouse_create();

    ESP_ERROR_CHECK(settings_init());
    ESP_ERROR_CHECK(settings_add_listener("display.", on_display_setting, NULL));
    ESP_ERROR_CHECK(board_init());

    if (audio_init(board_i2c_bus()) != ESP_OK) {
        ESP_LOGW(TAG, "audio unavailable");
    }
    if (net_init() != ESP_OK) {
        ESP_LOGE(TAG, "network unavailable");
    }
    if (weather_init() != ESP_OK) {
        ESP_LOGE(TAG, "weather module failed to start");
    }
    if (news_init() != ESP_OK) {
        ESP_LOGE(TAG, "news module failed to start");
    }
    if (mail_init() != ESP_OK) {
        ESP_LOGE(TAG, "mail module failed to start");
    }
    if (spotify_init() != ESP_OK) {
        ESP_LOGE(TAG, "spotify module failed to start");
    }

    ui_bridge_start();
    settings_t cfg;
    settings_get(&cfg);
    board_backlight_set(cfg.brightness);
    ESP_LOGI(TAG, "running; close the window to quit");

    for (;;) {
        board_lvgl_lock(-1);
        lv_timer_handler();
        board_lvgl_unlock();
        usleep(5000);
    }
    return 0;
}
