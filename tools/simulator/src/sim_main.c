/*
 * DeskCompanion simulator. Starts the same modules as main/main.c, but draws the
 * UI into an SDL window and takes the mouse as the touch screen.
 *
 *   mouse click  tap          drag left/right  swipe (change page)
 *   gear button  settings     "Change place"   place picker with keyboard
 *
 *   simulator [--sd <fat-image>]   the image is the uSD card (or set DESK_SD_IMAGE)
 *   simulator --shots <dir> [theme] screenshots of every theme, page and sheet (shots.c)
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "audio.h"
#include "board.h"
#include "core_settings.h"
#include "lvgl/drivers/sdl/lv_sdl_mouse.h"
#include "lvgl/drivers/sdl/lv_sdl_window.h"
#include "esp_err.h"
#include "esp_log.h"
#include "lvgl.h"
#include "net.h"
#include "location.h"
#include "sd_config.h"
#include "sdcard.h"
#include "sim_sdcard.h"
#include "settings.h"
#include "ui_bridge.h"
#include "ui_widget.h"

#define SCREEN_W 1920
#define SCREEN_H 480

static const char *TAG = "sim";

int  sim_shots(const char *dir, const char *only_theme);      /* shots.c */
void sim_nvs_set_file(const char *path);                       /* esp_sim.c */

static uint32_t tick_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}

static void on_display_setting(const char *key, void *ctx)
{
    (void)key; (void)ctx;
    core_cfg_t cfg;
    core_settings(&cfg);
    board_backlight_set(cfg.brightness);
}

static void unmount_at_exit(void)
{
    sdcard_unmount();       /* flush the image when the window is closed */
}

int main(int argc, char **argv)
{
    sim_sdcard_set_image(getenv("DESK_SD_IMAGE"));
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--sd") == 0 && i + 1 < argc) {
            sim_sdcard_set_image(argv[++i]);
        } else if (strcmp(argv[i], "--shots") == 0 && i + 1 < argc) {
            sim_nvs_set_file(NULL);     /* mock settings stay in memory */
            setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);
            tzset();
            return sim_shots(argv[i + 1], i + 2 < argc ? argv[i + 2] : NULL);
        } else {
            fprintf(stderr, "usage: %s [--sd <fat-image>] | --shots <dir> [theme]\n", argv[0]);
            return 2;
        }
    }

    lv_init();
    lv_tick_set_cb(tick_ms);

    lv_display_t *disp = lv_sdl_window_create(SCREEN_W, SCREEN_H);
    lv_sdl_window_set_title(disp, "DeskCompanion simulator");
    lv_sdl_mouse_create();

    ESP_ERROR_CHECK(settings_init());
    ESP_ERROR_CHECK(settings_add_listener("display.", on_display_setting, NULL));
    ESP_ERROR_CHECK(board_init());

    /* Same order as main/main.c: card, then the one-time DESK.CFG import, then the modules. */
    if (!sim_sdcard_image()) {
        ESP_LOGW(TAG, "No uSD card (start with --sd <image> to add one)");
    } else if (sdcard_mount() == ESP_OK) {
        atexit(unmount_at_exit);
        sd_config_import(NULL, NULL);
    }

    if (audio_init(board_i2c_bus()) != ESP_OK) {
        ESP_LOGW(TAG, "audio unavailable");
    }
    if (net_init() != ESP_OK) {
        ESP_LOGE(TAG, "network unavailable");
    }
    location_start();
    ui_widgets_start();

    ui_bridge_start();
    core_cfg_t cfg;
    core_settings(&cfg);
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
