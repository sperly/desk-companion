/*
 * The backlight and its schedule (see backlight.h).
 *
 * The touch device's read callback is wrapped: a touch updates the time of the last touch,
 * and a touch on the dark screen lights it and is reported to LVGL as no touch until the
 * finger lifts, so it presses no button and starts no swipe. A timer in the LVGL task
 * checks once a second. Before the clock is set (no NTP yet) the screen stays lit, since
 * the time of day is not known.
 */

#include "backlight.h"

#include <stdio.h>
#include <time.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "lvgl.h"

#include "board.h"
#include "core_settings.h"

#define WAKE_MS     (2 * 60 * 1000)     /* lit this long after the last touch, outside the hours */
#define CHECK_MS    1000
#define CLOCK_SET   1704067200          /* 2024-01-01: before that the clock was never set */

static const char *TAG = "backlight";

static SemaphoreHandle_t s_lock;
static lv_indev_read_cb_t s_read;       /* the touch driver's own */
static volatile uint32_t s_touch_ms;    /* when the screen was last touched */
static volatile bool s_dark;
static bool s_swallow;                  /* the touch that lit the screen, until the finger lifts */

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

/* The schedule keeps the screen lit now (or the time of day is not known). */
static bool scheduled(const core_cfg_t *c)
{
    if (core_schedule_always(c)) {
        return true;
    }
    const time_t t = time(NULL);
    if (t < CLOCK_SET) {
        return true;
    }
    struct tm tm;
    localtime_r(&t, &tm);
    return core_schedule_on(c, tm.tm_hour * 60 + tm.tm_min);
}

void backlight_apply(void)
{
    if (!s_lock) {
        return;                         /* not started: main lights the screen after the first frame */
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    core_cfg_t c;
    core_settings(&c);
    const bool lit = scheduled(&c) || now_ms() - s_touch_ms < WAKE_MS;
    const uint8_t level = lit ? c.brightness : 0;
    if (level != board_backlight_get()) {
        board_backlight_set(level);
        if (lit == s_dark) {
            ESP_LOGI(TAG, "%s", lit ? "lit" : "dark until touched");
        }
    }
    s_dark = !lit;
    xSemaphoreGive(s_lock);
}

static void touch_read(lv_indev_t *indev, lv_indev_data_t *data)
{
    s_read(indev, data);
    if (data->state != LV_INDEV_STATE_PRESSED) {
        s_swallow = false;
        return;
    }
    s_touch_ms = now_ms();
    if (s_dark) {
        s_swallow = true;
        backlight_apply();
    }
    if (s_swallow) {
        data->state = LV_INDEV_STATE_RELEASED;
    }
}

static void timer_cb(lv_timer_t *t)
{
    (void)t;
    backlight_apply();
}

void backlight_start(void)
{
    s_lock = xSemaphoreCreateMutex();
    s_touch_ms = now_ms();              /* lit for a while after start, whatever the hour */
    if (board_lvgl_lock(-1)) {
        for (lv_indev_t *in = lv_indev_get_next(NULL); in; in = lv_indev_get_next(in)) {
            if (lv_indev_get_type(in) == LV_INDEV_TYPE_POINTER && !s_read) {
                s_read = lv_indev_get_read_cb(in);
                lv_indev_set_read_cb(in, touch_read);
            }
        }
        lv_timer_create(timer_cb, CHECK_MS, NULL);
        board_lvgl_unlock();
    }
    if (!s_read) {
        ESP_LOGW(TAG, "no touch: the screen stays lit all day");
    }
    backlight_apply();
}

void backlight_describe(char *out, size_t n)
{
    core_cfg_t c;
    core_settings(&c);
    const char *state = s_dark ? "dark until touched" : "lit";
    if (core_schedule_always(&c)) {
        snprintf(out, n, "%s, all day", state);
    } else {
        snprintf(out, n, "%s, schedule %02d:%02d-%02d:%02d%s", state, c.on_from / 60, c.on_from % 60,
                 c.on_until / 60, c.on_until % 60, time(NULL) < CLOCK_SET ? " (clock not set: lit)" : "");
    }
}
