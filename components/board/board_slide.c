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
 *
 * The layered slide at the end of the file keeps the background still instead. Measured on
 * Aurora: 27 frames per second, 31 ms putting each frame together (three PPA blends).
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

static ppa_client_handle_t s_ppa, s_blend;

/* The layered slide's pictures, in the panel's orientation: the screen without pages, and the
 * page before and after (ARGB8888). See the layered slide below. */
static uint16_t *s_lay_bg;             /* kept between slides, until the UI hands over another */
static uint32_t *s_strip;              /* this slide's status strip, see strip_layer() */
static int32_t s_strip_col, s_strip_cols;
static uint32_t *s_lay[2];
static uint32_t *s_kept;               /* the last slide's new page, for the next slide to start from */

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

/* A landscape picture `px` (w x h, stride in bytes, colour mode cm, 2 or 4 bytes a pixel)
 * turned into the panel's orientation, at screen position (x, y) of `dst`. */
static bool turn_block(void *dst, size_t dst_size, ppa_srm_color_mode_t cm, const void *px, int32_t stride,
                       int32_t x, int32_t y, int32_t w, int32_t h)
{
    const int bpp = cm == PPA_SRM_COLOR_MODE_ARGB8888 ? 4 : 2;
    int32_t row, col, cols;
    to_panel(x, w, y, y + h, &row, &col, &cols);
    const ppa_srm_oper_config_t op = {
        .in.buffer = px,
        .in.pic_w = stride / bpp,
        .in.pic_h = h,
        .in.block_w = w,
        .in.block_h = h,
        .in.srm_cm = cm,
        .out.buffer = dst,
        .out.buffer_size = dst_size,
        .out.pic_w = BOARD_PANEL_NATIVE_W,
        .out.pic_h = BOARD_PANEL_NATIVE_H,
        .out.block_offset_x = col,
        .out.block_offset_y = row,
        .out.srm_cm = cm,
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

/* The landscape screen `px` (stride in bytes) turned into the panel's orientation. */
static bool turn(void *dst, const void *px, int32_t stride)
{
    return turn_block(dst, FB_BYTES, PPA_SRM_COLOR_MODE_RGB565, px, stride, 0, 0, SW, SH);
}

static bool ppa_ready(void)
{
    if (!s_ppa) {
        const ppa_client_config_t cfg = { .oper_type = PPA_OPERATION_SRM, .max_pending_trans_num = 1 };
        if (ppa_register_client(&cfg, &s_ppa) != ESP_OK) {
            s_ppa = NULL;
        }
    }
    if (!s_blend) {
        const ppa_client_config_t cfg = { .oper_type = PPA_OPERATION_BLEND, .max_pending_trans_num = 1 };
        if (ppa_register_client(&cfg, &s_blend) != ESP_OK) {
            s_blend = NULL;
        }
    }
    return s_ppa && s_blend;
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
    if (!ppa_ready()) {
        return false;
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

/* ===================================================== Layered slide == */

/*
 * The same slide with the background standing still, for backgrounds that change from left to
 * right (an image, a sideways gradient), where moving them shows. The UI hands over the screen
 * without its pages and the two pages as pictures with transparency (ARGB8888); each frame the
 * PPA lays the part of each page that shows over the background, two blend operations into the
 * frame buffer. Nothing is copied from the frame before: see-through cards show a different
 * piece of the background at every step.
 */

#define LAYER_BYTES (FB_BYTES * 2)

/* Lets go of the pictures; with keep, the background and the new page (as s_kept) stay. */
static void layers_free(bool keep)
{
    heap_caps_free(s_kept);
    s_kept = keep ? s_lay[1] : NULL;
    if (!keep) {
        heap_caps_free(s_lay[1]);
        heap_caps_free(s_lay_bg);
        s_lay_bg = NULL;
    }
    heap_caps_free(s_strip);
    heap_caps_free(s_lay[0]);
    s_strip = NULL;
    s_lay[0] = s_lay[1] = NULL;
}

/* The status strip (ARGB8888, w x h at x, y) turned into s_strip: panel columns
 * [s_strip_col, s_strip_col + s_strip_cols) of every row. Each frame lays it over the
 * background there, and the pages are laid over the other columns. */
static bool strip_layer(const void *px, int32_t stride, int32_t x, int32_t y, int32_t w, int32_t h)
{
    if (x != 0 || w != SW) {
        return false;                   /* it must span the screen */
    }
    int32_t row;
    to_panel(x, w, y, y + h, &row, &s_strip_col, &s_strip_cols);
    const size_t bytes = ((size_t)w * h * 4 + ALIGN - 1) & ~(size_t)(ALIGN - 1);
    heap_caps_free(s_strip);
    s_strip = heap_caps_aligned_alloc(ALIGN, bytes, MALLOC_CAP_SPIRAM);
    if (!s_strip) {
        return false;
    }
    const ppa_srm_oper_config_t op = {
        .in = { .buffer = px, .pic_w = stride / 4, .pic_h = h, .block_w = w, .block_h = h,
                .srm_cm = PPA_SRM_COLOR_MODE_ARGB8888 },
        .out = { .buffer = s_strip, .buffer_size = bytes, .pic_w = s_strip_cols, .pic_h = w,
                 .srm_cm = PPA_SRM_COLOR_MODE_ARGB8888 },
#if CONFIG_DESK_DISPLAY_ROTATION_DEG == 90
        .rotation_angle = PPA_SRM_ROTATION_ANGLE_270,
#else
        .rotation_angle = PPA_SRM_ROTATION_ANGLE_90,
#endif
        .scale_x = 1.0f,
        .scale_y = 1.0f,
        .mode = PPA_TRANS_MODE_BLOCKING,
    };
    return ppa_do_scale_rotate_mirror(s_ppa, &op) == ESP_OK;
}

bool board_slide_layer(int which, const void *px, int32_t stride, int32_t x, int32_t y, int32_t w, int32_t h)
{
#if CONFIG_DESK_DISPLAY_ROTATION_DEG != 90 && CONFIG_DESK_DISPLAY_ROTATION_DEG != 270
    return false;
#endif
    if (which == 0 && !px) {            /* the background of the last slide */
        return s_lay_bg != NULL;
    }
    if (which == 3) {
        return px && ppa_ready() && strip_layer(px, stride, x, y, w, h);
    }
    if (which == 1 && !px) {            /* the page the last slide ended on, as it was */
        if (!s_kept || s_lay[0]) {
            return false;
        }
        s_lay[0] = s_kept;
        s_kept = NULL;
        return true;
    }
    if (which == 1) {
        heap_caps_free(s_kept);         /* out of date */
        s_kept = NULL;
    }
    if (!px || which < 0 || which > 2 || !ppa_ready() || x < 0 || y < 0 || x + w > SW || y + h > SH) {
        return false;
    }
    if (which == 0) {
        if (!s_lay_bg) {
            s_lay_bg = heap_caps_aligned_alloc(ALIGN, FB_BYTES, MALLOC_CAP_SPIRAM);
        }
        return s_lay_bg && stride >= SW * 2 && turn(s_lay_bg, px, stride);
    }
    uint32_t **lay = &s_lay[which - 1];
    if (!*lay) {
        /* Zeroed: transparent around the page. */
        *lay = heap_caps_aligned_calloc(ALIGN, 1, LAYER_BYTES, MALLOC_CAP_SPIRAM);
        if (*lay) {
            esp_cache_msync(*lay, LAYER_BYTES, ESP_CACHE_MSYNC_FLAG_DIR_C2M);   /* before the PPA writes */
        }
    }
    return *lay && turn_block(*lay, LAYER_BYTES, PPA_SRM_COLOR_MODE_ARGB8888, px, stride, x, y, w, h);
}

/* Screen columns [x, x + n) of the frame: background with columns [lx, lx + n) of layer `lay`. */
static bool blend_columns(uint16_t *fb, const uint32_t *lay, int32_t x, int32_t lx, int32_t n)
{
    if (n <= 0) {
        return true;
    }
    int32_t row, lrow, col, w;
    to_panel(x, n, 0, SH, &row, &col, &w);
    to_panel(lx, n, 0, SH, &lrow, &col, &w);
    /* The panel columns the strip does not cover: it is at one end of every row. */
    const int32_t c0 = s_strip && s_strip_col == 0 ? s_strip_cols : 0;
    const int32_t cn = BOARD_PANEL_NATIVE_W - (s_strip ? s_strip_cols : 0);
    const ppa_blend_oper_config_t op = {
        .in_bg = { .buffer = s_lay_bg, .pic_w = BOARD_PANEL_NATIVE_W, .pic_h = BOARD_PANEL_NATIVE_H,
                   .block_w = cn, .block_h = n, .block_offset_x = c0, .block_offset_y = row,
                   .blend_cm = PPA_BLEND_COLOR_MODE_RGB565 },
        .in_fg = { .buffer = lay, .pic_w = BOARD_PANEL_NATIVE_W, .pic_h = BOARD_PANEL_NATIVE_H,
                   .block_w = cn, .block_h = n, .block_offset_x = c0, .block_offset_y = lrow,
                   .blend_cm = PPA_BLEND_COLOR_MODE_ARGB8888 },
        .out = { .buffer = fb, .buffer_size = FB_BYTES, .pic_w = BOARD_PANEL_NATIVE_W,
                 .pic_h = BOARD_PANEL_NATIVE_H, .block_offset_x = c0, .block_offset_y = row,
                 .blend_cm = PPA_BLEND_COLOR_MODE_RGB565 },
        .bg_alpha_update_mode = PPA_ALPHA_NO_CHANGE,
        .fg_alpha_update_mode = PPA_ALPHA_NO_CHANGE,
        .mode = PPA_TRANS_MODE_BLOCKING,
    };
    return ppa_do_blend(s_blend, &op) == ESP_OK;
}

/* The status strip over the background, the whole length of the screen. */
static bool blend_strip(uint16_t *fb)
{
    if (!s_strip) {
        return true;
    }
    const ppa_blend_oper_config_t op = {
        .in_bg = { .buffer = s_lay_bg, .pic_w = BOARD_PANEL_NATIVE_W, .pic_h = BOARD_PANEL_NATIVE_H,
                   .block_w = s_strip_cols, .block_h = BOARD_PANEL_NATIVE_H, .block_offset_x = s_strip_col,
                   .blend_cm = PPA_BLEND_COLOR_MODE_RGB565 },
        .in_fg = { .buffer = s_strip, .pic_w = s_strip_cols, .pic_h = BOARD_PANEL_NATIVE_H,
                   .block_w = s_strip_cols, .block_h = BOARD_PANEL_NATIVE_H,
                   .blend_cm = PPA_BLEND_COLOR_MODE_ARGB8888 },
        .out = { .buffer = fb, .buffer_size = FB_BYTES, .pic_w = BOARD_PANEL_NATIVE_W,
                 .pic_h = BOARD_PANEL_NATIVE_H, .block_offset_x = s_strip_col,
                 .blend_cm = PPA_BLEND_COLOR_MODE_RGB565 },
        .bg_alpha_update_mode = PPA_ALPHA_NO_CHANGE,
        .fg_alpha_update_mode = PPA_ALPHA_NO_CHANGE,
        .mode = PPA_TRANS_MODE_BLOCKING,
    };
    return ppa_do_blend(s_blend, &op) == ESP_OK;
}

/* One frame, the pages moved `d` columns. */
static bool compose_layers(uint16_t *fb, int dir, int32_t d)
{
    const uint32_t *from = s_lay[0], *to = s_lay[1];
    bool ok;
    if (dir > 0) {      /* the new page comes in from the right */
        ok = blend_columns(fb, from, 0, d, SW - d) && blend_columns(fb, to, SW - d, 0, d);
    } else {
        ok = blend_columns(fb, to, 0, SW - d, d) && blend_columns(fb, from, d, 0, SW - d);
    }
    return ok && blend_strip(fb);
}

bool board_slide_layers(int dir, uint32_t ms)
{
    lv_display_t *disp = board_display();
    if (!dir || !disp || !s_lay_bg || !s_lay[0] || !s_lay[1] || esp_lv_adapter_set_dummy_draw(disp, true) != ESP_OK) {
        layers_free(false);
        return false;
    }
    const int64_t t1 = esp_timer_get_time();
    int frames = 0;
    int64_t compose_us = 0;
    bool ok = true;
    const uint16_t *prev = esp_lv_adapter_get_shown_buf(disp);
    while (ok) {
        uint16_t *fb = esp_lv_adapter_dummy_draw_get_free_buf(disp);
        if (!fb || fb == prev) {
            ok = false;
            break;
        }
        const float t = (float)(esp_timer_get_time() - t1) / (ms * 1000.0f);
        const float u = t >= 1.0f ? 0.0f : 1.0f - t;
        const int32_t d = SW - (int32_t)(u * u * u * SW);     /* ease out */
        const int64_t c0 = esp_timer_get_time();
        ok = compose_layers(fb, dir, d);
        compose_us += esp_timer_get_time() - c0;
        ok = ok && esp_lv_adapter_dummy_draw_flush_buf(disp, fb) == ESP_OK;
        frames += ok;
        prev = fb;
        if (d >= SW) {
            break;
        }
    }
    const int64_t t2 = esp_timer_get_time();
    esp_lv_adapter_set_dummy_draw(disp, false);         /* LVGL redraws the whole screen */
    layers_free(ok);
    if (!ok) {
        ESP_LOGW(TAG, "layered slide stopped after %d frames", frames);
    }
    ESP_LOGI(TAG, "layered: %d frames in %d ms (%d fps), %d ms putting each together", frames,
             (int)((t2 - t1) / 1000), (int)(t2 > t1 ? frames * 1000000LL / (t2 - t1) : 0),
             (int)(frames ? compose_us / frames / 1000 : 0));
    return true;
}
