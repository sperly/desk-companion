/*
 * Board services on the PC. The display is the SDL window, which the main loop drives.
 * board_lvgl_lock() is a recursive mutex, as on the device.
 */
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>

#include "board.h"
#include "esp_log.h"

static pthread_mutex_t s_lvgl_lock;
static pthread_once_t s_once = PTHREAD_ONCE_INIT;
static uint8_t s_brightness = 100;

static void lock_init(void)
{
    pthread_mutexattr_t attr;
    pthread_mutexattr_init(&attr);
    pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&s_lvgl_lock, &attr);
    pthread_mutexattr_destroy(&attr);
}

esp_err_t board_init(void)
{
    pthread_once(&s_once, lock_init);
    ESP_LOGI("board", "simulator: window display, no I2C, no touch controller");
    return ESP_OK;
}

bool board_has_display(void)
{
    return true;
}

i2c_master_bus_handle_t board_i2c_bus(void)
{
    return NULL;
}

lv_display_t *board_display(void)
{
    return lv_display_get_default();
}

bool board_lvgl_lock(int timeout_ms)
{
    (void)timeout_ms;               /* the mutex is never held for long, so waiting is always fine */
    pthread_once(&s_once, lock_init);
    pthread_mutex_lock(&s_lvgl_lock);
    return true;
}

void board_lvgl_unlock(void)
{
    pthread_mutex_unlock(&s_lvgl_lock);
}

esp_err_t board_backlight_set(uint8_t percent)
{
    s_brightness = percent > 100 ? 100 : percent;
    ESP_LOGI("board", "backlight %u%%", s_brightness);
    return ESP_OK;
}

uint8_t board_backlight_get(void)
{
    return s_brightness;
}

/* No frame buffers of a panel to slide in: the page changes at once. */
bool board_slide(const void *px, int32_t stride, int dir, int32_t keep_h, uint32_t ms)
{
    (void)px; (void)stride; (void)dir; (void)keep_h; (void)ms;
    return false;
}

bool board_slide_layer(int which, const void *px, int32_t stride, int32_t x, int32_t y, int32_t w, int32_t h)
{
    (void)which; (void)px; (void)stride; (void)x; (void)y; (void)w; (void)h;
    return false;
}

bool board_slide_layers(int dir, uint32_t ms)
{
    (void)dir; (void)ms;
    return false;
}
