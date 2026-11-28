/*
 * uibench: how long the dashboard takes to draw on this chip, with no panel connected.
 *
 * The UI normally starts only when a display is found. Here a bare LVGL display of the
 * panel size is created with the same partial-buffer setup as the display adapter, the
 * real dashboard is built on it, and each frame LVGL renders is timed between the
 * RENDER_START and RENDER_READY events. The flush callback does no work (no DSI
 * transfer), so the numbers are the drawing cost only. Every frame is a full repaint
 * of the screen, which is the slowest case the dashboard can produce.
 *
 * The host has no lock, so ui_lock() returns false and the services never touch LVGL
 * from their own tasks while the benchmark runs.
 */

#include "ui_bench.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "board.h"
#include "core_settings.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "net.h"
#include "ui.h"

#define BENCH_W          1920
#define BENCH_H          480
#define BENCH_ROWS       50      /* partial buffer height, as the display adapter uses */
#define BENCH_BPP        2       /* RGB565 */
#define BENCH_TASK_STACK (20 * 1024)
#define FRAMES_PER_STEP  60
#define FRAMES_PER_PAGE  30
#define FRAMES_PER_THEME 10
#define MAX_ROWS         32      /* room for the table: warm-up, pages and themes */

typedef struct {
    char     name[24];
    uint32_t frames;
    uint64_t render_us_sum;
    uint64_t render_us_max;
    uint64_t px_sum;             /* pixels flushed in all frames of the step */
    uint64_t switch_us;          /* wall time of the switch call, 0 for a plain repaint */
} step_t;

static step_t s_step;
static bool s_frame_open;
static int64_t s_frame_start_us;
static uint64_t s_frame_px;
static bool s_ran;

static uint32_t bench_tick_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static void bench_flush(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
    (void)px_map;
    s_frame_px += (uint64_t)lv_area_get_width(area) * (uint64_t)lv_area_get_height(area);
    lv_display_flush_ready(disp);
}

static void on_render_start(lv_event_t *e)
{
    (void)e;
    s_frame_open = true;
    s_frame_px = 0;
    s_frame_start_us = esp_timer_get_time();
}

static void on_render_ready(lv_event_t *e)
{
    (void)e;
    if (!s_frame_open) {
        return;
    }
    s_frame_open = false;
    const uint64_t us = (uint64_t)(esp_timer_get_time() - s_frame_start_us);
    s_step.frames++;
    s_step.render_us_sum += us;
    if (us > s_step.render_us_max) {
        s_step.render_us_max = us;
    }
    s_step.px_sum += s_frame_px;
}

/* Invalidate the whole screen and draw one frame now (flush is synchronous here). */
static void repaint_once(lv_display_t *disp)
{
    lv_obj_invalidate(lv_screen_active());
    lv_timer_ready(lv_display_get_refr_timer(disp));
    lv_timer_handler();
}

static void step_begin(const char *name)
{
    memset(&s_step, 0, sizeof(s_step));
    strlcpy(s_step.name, name, sizeof(s_step.name));
}

typedef struct {
    char     name[24];
    uint32_t frames;
    double   avg_ms;
    double   max_ms;
    double   mpx;
    double   fps;
    double   switch_ms;
} row_t;

static row_t s_rows[MAX_ROWS];
static int s_row_count;

static void step_end(void)
{
    if (s_row_count >= MAX_ROWS) {
        return;
    }
    row_t *r = &s_rows[s_row_count++];
    strlcpy(r->name, s_step.name, sizeof(r->name));
    r->frames = s_step.frames;
    r->switch_ms = s_step.switch_us / 1000.0;
    if (s_step.frames == 0) {
        r->avg_ms = r->max_ms = r->mpx = r->fps = 0;
        return;
    }
    r->avg_ms = (s_step.render_us_sum / (double)s_step.frames) / 1000.0;
    r->max_ms = s_step.render_us_max / 1000.0;
    r->mpx = (s_step.px_sum / (double)s_step.frames) / 1e6;
    r->fps = r->avg_ms > 0 ? 1000.0 / r->avg_ms : 0;
}

static void print_table(void)
{
    printf("\n%-16s %7s %9s %9s %10s %9s %10s\n", "step", "frames", "avg ms", "max ms",
           "Mpx/frame", "fps max", "switch ms");
    for (int i = 0; i < s_row_count; i++) {
        const row_t *r = &s_rows[i];
        if (r->frames == 0) {
            printf("%-16s %7u   no frames drawn\n", r->name, (unsigned)r->frames);
            continue;
        }
        printf("%-16s %7u %9.2f %9.2f %10.3f %9.1f ", r->name, (unsigned)r->frames,
               r->avg_ms, r->max_ms, r->mpx, r->fps);
        if (r->switch_ms > 0) {
            printf("%10.2f\n", r->switch_ms);
        } else {
            printf("%10s\n", "-");
        }
    }
}

static void run_steps(lv_display_t *disp)
{
    /* Full repaints: the dashboard as it is now. */
    step_begin("full repaint");
    for (int i = 0; i < FRAMES_PER_STEP; i++) {
        repaint_once(disp);
    }
    step_end();

    /* Each page, one at a time. The switch itself is timed in the first frame. */
    const int pages = ui_page_count();
    for (int p = 0; p < pages; p++) {
        char name[24];
        snprintf(name, sizeof(name), "page %d", p + 1);
        step_begin(name);
        const int64_t t0 = esp_timer_get_time();
        ui_show_page(p);
        repaint_once(disp);
        s_step.switch_us = (uint64_t)(esp_timer_get_time() - t0);
        for (int i = 1; i < FRAMES_PER_PAGE; i++) {
            repaint_once(disp);
        }
        step_end();
    }
    ui_show_page(0);

    /* Each theme, one at a time (restyles every widget). */
    const int themes = ui_theme_count();
    for (int t = 0; t < themes; t++) {
        char name[24];
        snprintf(name, sizeof(name), "theme %s", ui_theme_name(t));
        step_begin(name);
        const int64_t t0 = esp_timer_get_time();
        ui_set_theme(t);
        repaint_once(disp);
        s_step.switch_us = (uint64_t)(esp_timer_get_time() - t0);
        for (int i = 1; i < FRAMES_PER_THEME; i++) {
            repaint_once(disp);
        }
        step_end();
    }
}

/* Runs in its own task: LVGL's render path needs more stack than the console has. */
static TaskHandle_t s_waiter;
static void print_heap(const char *when)
{
    printf("uibench: %s: internal free %u KB, largest block %u KB; PSRAM free %u KB\n", when,
           (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
           (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024),
           (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
}

static void bench_task(void *arg)
{
    (void)arg;
    print_heap("start");
    lv_init();
    lv_tick_set_cb(bench_tick_ms);

    const size_t bytes = (size_t)BENCH_W * BENCH_ROWS * BENCH_BPP;
    uint8_t *buf1 = heap_caps_aligned_alloc(64, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    uint8_t *buf2 = heap_caps_aligned_alloc(64, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf1 || !buf2) {
        printf("uibench: out of PSRAM for the render buffers\n");
        goto done;
    }

    lv_display_t *disp = lv_display_create(BENCH_W, BENCH_H);
    lv_display_set_flush_cb(disp, bench_flush);
    lv_display_set_buffers(disp, buf1, buf2, bytes, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_add_event_cb(disp, on_render_start, LV_EVENT_RENDER_START, NULL);
    lv_display_add_event_cb(disp, on_render_ready, LV_EVENT_RENDER_READY, NULL);

    core_cfg_t cfg;
    core_settings(&cfg);
    ui_init(cfg.theme);
    print_heap("after ui_init");
    const int original_theme = ui_get_theme();

    printf("uibench: %dx%d, %d-row partial buffers, RGB565, flush not timed\n",
           BENCH_W, BENCH_H, BENCH_ROWS);
    printf("network: %s (cards show what the services have fetched)\n",
           net_is_connected() ? "connected" : "not connected");

    /* Warm up: the first frames build the style and font caches. */
    step_begin("warm-up");
    for (int i = 0; i < 5; i++) {
        repaint_once(disp);
    }
    step_end();
    s_row_count = 0;

    run_steps(disp);
    ui_set_theme(original_theme);

    print_table();
    printf("\nA 60 Hz panel refreshes 60 times a second, so a frame must take under 16.7 ms.\n");
    printf("Real screens change less than a full repaint, so typical frames are cheaper.\n");

done:
    heap_caps_free(buf1);
    heap_caps_free(buf2);
    xTaskNotifyGive(s_waiter);
    vTaskDelete(NULL);
}

int ui_bench_run(void)
{
    if (board_has_display()) {
        printf("a display is connected: the UI is already running on it\n");
        return 1;
    }
    if (s_ran) {
        printf("uibench already ran since boot; reboot to run it again\n");
        return 1;
    }
    s_ran = true;

    s_waiter = xTaskGetCurrentTaskHandle();
    if (xTaskCreate(bench_task, "uibench", BENCH_TASK_STACK, NULL, 5, NULL) != pdPASS) {
        printf("uibench: could not start the task\n");
        s_ran = false;
        return 1;
    }
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    return 0;
}
