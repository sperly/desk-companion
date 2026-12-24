/*
 * Page slides straight in the panel's frame buffers.
 *
 * Through LVGL every frame of a slide is drawn again: a slide of the pages as pictures ran at
 * 7-9 frames per second there. Here LVGL steps aside (the display adapter's dummy draw mode)
 * and the frames are put together in the panel's own orientation from the frame on screen
 * when the slide starts and a picture of the screen after it, which the UI draws once and
 * the PPA turns. Each frame takes what still shows of the old screen from the frame before
 * it. Measured: 28-29 frames per second.
 *
 * The panel is mounted sideways, so a column of the landscape screen is a row of the panel's
 * frame buffer, and moving the screen sideways moves whole rows. A frame is two memcpy runs
 * (the part of each screen that shows) and then the status strip at the bottom put back where
 * it was, a short piece of every row. Nothing is drawn. Afterwards LVGL takes the panel back
 * and redraws the screen, which by then shows the same thing.
 *
 * Runs in the LVGL task (from the UI's swipe handler), which waits until the slide is over.
 */

#include "board.h"

#include <string.h>

#include "sdkconfig.h"
#include "esp_cache.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_lv_adapter.h"
#include "esp_timer.h"
#include "driver/ppa.h"

#define SW       BOARD_PANEL_NATIVE_H   /* the landscape screen: 1920 wide */
#define SH       BOARD_PANEL_NATIVE_W   /* 480 high */
#define FB_BYTES ((size_t)BOARD_PANEL_NATIVE_W * BOARD_PANEL_NATIVE_H * 2)
#define ALIGN    128                    /* PPA output: whole cache lines */

static const char *TAG = "slide";

static ppa_client_handle_t s_ppa;

/*
 * Where a block of the landscape screen is in a frame buffer: columns [x, x + n) and rows
 * [y0, y1) of the screen are panel rows [*row, *row + n) and panel columns [*col, *col + *w).
 * The adapter turns the screen this way (see rotate_copy_strided_region()).
 */
static void to_panel(int32_t x, int32_t n, int32_t y0, int32_t y1, int32_t *row, int32_t *col, int32_t *w)
{
#if CONFIG_DESK_DISPLAY_ROTATION_DEG == 90
    *row = x;
    *col = SH - y1;
#else   /* 270 */
    *row = SW - x - n;
    *col = y0;
#endif
    *w = y1 - y0;
}

/* Screen columns [src_x, src_x + n) of picture `src`, top to bottom, to column dst_x of `dst`:
 * one run of whole panel rows, so a plain memcpy. */
static void copy_columns(uint16_t *dst, const uint16_t *src, int32_t dst_x, int32_t src_x, int32_t n)
{
    if (n <= 0) {
        return;
    }
    int32_t src_row, dst_row, col, w;
    to_panel(src_x, n, 0, SH, &src_row, &col, &w);
    to_panel(dst_x, n, 0, SH, &dst_row, &col, &w);
    memcpy(dst + (size_t)dst_row * BOARD_PANEL_NATIVE_W, src + (size_t)src_row * BOARD_PANEL_NATIVE_W,
           (size_t)n * BOARD_PANEL_NATIVE_W * 2);
}

/* The landscape picture `px` (stride in bytes) turned into the panel's orientation. */
static bool turn(void *dst, const void *px, int32_t stride)
{
    const ppa_srm_oper_config_t op = {
        .in.buffer = px,
        .in.pic_w = stride / 2,
        .in.pic_h = SH,
        .in.block_w = SW,
        .in.block_h = SH,
        .in.srm_cm = PPA_SRM_COLOR_MODE_RGB565,
        .out.buffer = dst,
        .out.buffer_size = FB_BYTES,
        .out.pic_w = BOARD_PANEL_NATIVE_W,
        .out.pic_h = BOARD_PANEL_NATIVE_H,
        .out.srm_cm = PPA_SRM_COLOR_MODE_RGB565,
#if CONFIG_DESK_DISPLAY_ROTATION_DEG == 90
        .rotation_angle = PPA_SRM_ROTATION_ANGLE_270,     /* PPA angles turn counter-clockwise */
#else
        .rotation_angle = PPA_SRM_ROTATION_ANGLE_90,
#endif
        .scale_x = 1.0f,
        .scale_y = 1.0f,
        .mode = PPA_TRANS_MODE_BLOCKING,
    };
    return ppa_do_scale_rotate_mirror(s_ppa, &op) == ESP_OK;
}

/*
 * One frame, the screens moved `d` columns: what still shows of the old screen comes from the
 * previous frame `prev` (moved `pd` columns; at first the frame on screen, pd 0), so it is
 * never copied out first. Then the strip below `keep_y` is put back from the new screen (a
 * short piece of every panel row). The CPU copies: the PPA's plain block copy measured 46 ms a
 * frame, memcpy about 31.
 */
static void compose(uint16_t *fb, const uint16_t *prev, int32_t pd, const uint16_t *to, int dir, int32_t d,
                    int32_t keep_y)
{
    if (dir > 0) {      /* the new page comes in from the right */
        copy_columns(fb, prev, 0, d - pd, SW - d);
        copy_columns(fb, to, SW - d, 0, d);
    } else {
        copy_columns(fb, to, 0, SW - d, d);
        copy_columns(fb, prev, d, pd, SW - d);
    }
    if (d < SW) {       /* the last frame is the new screen, strip and all */
        int32_t row, col, w;
        to_panel(0, SW, keep_y, SH, &row, &col, &w);
        for (int32_t r = 0; r < BOARD_PANEL_NATIVE_H; r++) {
            const size_t at = (size_t)r * BOARD_PANEL_NATIVE_W + col;
            memcpy(fb + at, to + at, (size_t)w * 2);
        }
    }
    esp_cache_msync(fb, FB_BYTES, ESP_CACHE_MSYNC_FLAG_DIR_C2M);     /* the panel reads memory */
}

bool board_slide(const void *px, int32_t stride, int dir, int32_t keep_h, uint32_t ms)
{
#if CONFIG_DESK_DISPLAY_ROTATION_DEG != 90 && CONFIG_DESK_DISPLAY_ROTATION_DEG != 270
    return false;       /* the screen would not be landscape */
#endif
    lv_display_t *disp = board_display();
    if (!disp || !px || stride < SW * 2) {
        return false;
    }
    if (!s_ppa) {
        const ppa_client_config_t cfg = { .oper_type = PPA_OPERATION_SRM, .max_pending_trans_num = 1 };
        if (ppa_register_client(&cfg, &s_ppa) != ESP_OK) {
            s_ppa = NULL;
            return false;
        }
    }

    const int64_t t0 = esp_timer_get_time();
    void *to = heap_caps_aligned_alloc(ALIGN, FB_BYTES, MALLOC_CAP_SPIRAM);
    if (!to || esp_lv_adapter_set_dummy_draw(disp, true) != ESP_OK) {
        ESP_LOGW(TAG, "no memory for a page slide");
        heap_caps_free(to);
        return false;
    }

    /* The frame on screen is the first frame's source. The pipeline keeps the frame just
     * handed over intact until two more are in, so each frame can read the previous one. */
    const uint16_t *prev = esp_lv_adapter_get_shown_buf(disp);
    uint16_t *fb = esp_lv_adapter_dummy_draw_get_free_buf(disp);
    bool ok = prev && fb && prev != fb && turn(to, px, stride);
    if (ok) {
        /* Drop cached lines: the PPA and LVGL's flush write it behind the cache. */
        esp_cache_msync((void *)prev, FB_BYTES, ESP_CACHE_MSYNC_FLAG_DIR_M2C);
    }
    const int64_t t1 = esp_timer_get_time();

    int frames = 0;
    int64_t compose_us = 0;
    int32_t pd = 0;
    const int32_t keep_y = SH - keep_h;
    while (ok) {
        const float t = (float)(esp_timer_get_time() - t1) / (ms * 1000.0f);
        const float u = t >= 1.0f ? 0.0f : 1.0f - t;
        const int32_t d = SW - (int32_t)(u * u * u * SW);     /* ease out */
        const int64_t c0 = esp_timer_get_time();
        compose(fb, prev, pd, to, dir, d, keep_y);
        compose_us += esp_timer_get_time() - c0;
        ok = esp_lv_adapter_dummy_draw_flush_buf(disp, fb) == ESP_OK;
        frames += ok;
        if (!ok || d >= SW) {
            break;
        }
        prev = fb;
        pd = d;
        fb = esp_lv_adapter_dummy_draw_get_free_buf(disp);
        ok = fb != NULL && fb != prev;
    }
    const int64_t t2 = esp_timer_get_time();

    esp_lv_adapter_set_dummy_draw(disp, false);         /* LVGL redraws the whole screen */
    heap_caps_free(to);
    if (!ok) {
        ESP_LOGW(TAG, "page slide stopped after %d frames", frames);
    }
    ESP_LOGI(TAG, "new screen turned in %d ms, then %d frames in %d ms (%d fps), %d ms putting each together",
             (int)((t1 - t0) / 1000), frames, (int)((t2 - t1) / 1000),
             (int)(t2 > t1 ? frames * 1000000LL / (t2 - t1) : 0), (int)(frames ? compose_us / frames / 1000 : 0));
    return true;
}
